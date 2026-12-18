#include "alarms.h"

#include <cstdio>
#include <cstring>
#include <new>
#include "config.h"
#include "driver/gpio.h"
#include "esp_console.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "provisioning.h"
#include "quality.h"
#include "settings.h"

static const char *TAG = "alarm";

namespace {

struct ValueText {
    const char *key;   // as in the JSON messages
    const char *name;
    const char *unit;
};
constexpr ValueText TEXT[ALARM_VALUES] = {
    {"temperature_c", "temperature", "\xC2\xB0" "C"},
    {"humidity_rh", "humidity", "%RH"},
    {"pressure_msl_hpa", "pressure", "hPa"},
};
constexpr const char *SIDE[ALARM_SIDES] = {"min", "max"};

constexpr AlarmRules RULES = {
    config::ALARM_CONFIRM_MS,
    config::ALARM_CONFIRM_READINGS,
    {config::ALARM_MARGIN_TEMP_C, config::ALARM_MARGIN_HUM_RH, config::ALARM_MARGIN_PRESS_HPA},
};
constexpr BeepPattern BEEPS = {config::BUZZER_BEEP_MS, config::BUZZER_BEEPS, config::BUZZER_REPEAT_MS};
static_assert(BEEPS.group_ms() < config::BUZZER_REPEAT_MS, "The beeps do not fit the repetition");

SemaphoreHandle_t s_lock = nullptr;  // protects everything below
AlarmEngine *s_engine = nullptr;     // created once by init()
esp_timer_handle_t s_beep_timer = nullptr;
int64_t s_sound_start_ms = 0;
int64_t s_sound_total_ms = 0;        // 0 = silent
int64_t s_sounding_alarm_ms = -1;    // alarm the sound belongs to, -1 = none

struct Lock {
    Lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_lock); }
};

int64_t now_ms() { return esp_timer_get_time() / 1000; }

// --- Buzzer (FR-17.6); all with the lock held --------------------------------

void buzzer_level(bool on)
{
    gpio_set_level(config::BUZZER_PIN, on != config::BUZZER_ACTIVE_LOW);
}

void step_sound()
{
    uint32_t next = 0;
    const bool on = BEEPS.sound_at(now_ms() - s_sound_start_ms, s_sound_total_ms, next);
    buzzer_level(on);
    if (next == 0) {
        s_sound_total_ms = 0;
    } else if (esp_timer_start_once(s_beep_timer, static_cast<uint64_t>(next) * 1000) != ESP_OK) {
        buzzer_level(false);  // never left sounding without a next step
        s_sound_total_ms = 0;
    }
}

void on_beep_timer(void *)
{
    Lock lock;
    // Stopped, or started anew, while this callback waited for the lock: the
    // timer then runs for the new sound, or the sound is over.
    if (s_sound_total_ms != 0 && !esp_timer_is_active(s_beep_timer)) {
        step_sound();
    }
}

void stop_sound()
{
    if (s_beep_timer != nullptr) {
        esp_timer_stop(s_beep_timer);  // fails harmlessly when not running
        s_sound_total_ms = 0;
        buzzer_level(false);
    }
}

void start_sound(int64_t start_ms, int64_t total_ms)
{
    stop_sound();
    if (s_beep_timer != nullptr) {
        s_sound_start_ms = start_ms;
        s_sound_total_ms = total_ms;
        step_sound();
    }
}

// The sound follows the newest alarm not acknowledged.
void follow_alarms()
{
    const int64_t newest = s_engine->newest_unacknowledged_ms();
    if (newest == s_sounding_alarm_ms) {
        return;
    }
    s_sounding_alarm_ms = newest;
    if (newest < 0) {
        stop_sound();
    } else {
        start_sound(newest, config::BUZZER_MAX_MS);
    }
}

esp_err_t init_buzzer()
{
    // The level first, so the pin never drives the buzzer on.
    buzzer_level(false);
    gpio_config_t io_cfg = {};
    io_cfg.pin_bit_mask = 1ULL << config::BUZZER_PIN;
    io_cfg.mode = GPIO_MODE_OUTPUT;
    esp_err_t err = gpio_config(&io_cfg);
    if (err != ESP_OK) {
        return err;
    }
    esp_timer_create_args_t args = {};
    args.callback = on_beep_timer;
    args.name = "beep";
    return esp_timer_create(&args, &s_beep_timer);
}

// --- Console -----------------------------------------------------------------

int cmd_alarm(int argc, char **argv)
{
    if (argc < 2) {
        alarms::print_status();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "test") == 0) {
        if (s_beep_timer == nullptr) {
            printf("No buzzer: switch it on in `idf.py menuconfig` -> \"Weather Station\"\n");
            return 1;
        }
        if (provisioning::active()) {
            printf("Not available in setup mode\n");
            return 1;
        }
        Lock lock;
        if (s_sound_total_ms != 0) {
            printf("The buzzer is already in use\n");
            return 1;
        }
        start_sound(now_ms(), BEEPS.group_ms());
        printf("Buzzer test: %lu beeps on GPIO %d\n", static_cast<unsigned long>(config::BUZZER_BEEPS),
               static_cast<int>(config::BUZZER_PIN));
        return 0;
    }
    printf("Usage: alarm | alarm test\n");
    return 1;
}

}  // namespace

namespace alarms {

esp_err_t init()
{
    if (config::BUZZER_ENABLED) {
        const esp_err_t err = init_buzzer();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Buzzer unavailable: %s", esp_err_to_name(err));
        }
    }
    s_lock = xSemaphoreCreateMutex();
    s_engine = new (std::nothrow) AlarmEngine(settings::get().alarm_limits, RULES);
    return s_lock != nullptr && s_engine != nullptr ? ESP_OK : ESP_ERR_NO_MEM;
}

void update(const Bme280Data &reading)
{
    if (provisioning::active()) {
        return;  // FR-17.4
    }
    const float values[ALARM_VALUES] = {reading.temperature_c, reading.humidity_rh,
                                        quality::to_msl(reading.pressure_hpa)};
    AlarmEngine::Event events[AlarmEngine::MAX_EVENTS];
    size_t count;
    {
        Lock lock;
        count = s_engine->update(now_ms(), values, events);
        follow_alarms();
    }
    for (size_t i = 0; i < count; i++) {
        const AlarmEngine::Event &e = events[i];
        const ValueText &t = TEXT[e.value];
        const float limit = settings::get().alarm_limits.at[e.value][e.side];
        if (e.started) {
            ESP_LOGW(TAG, "Alarm: %s %.2f %s, %s the %s of %.1f %s", t.name, e.reading, t.unit,
                     e.side == ALARM_MAX ? "above" : "below", SIDE[e.side], limit, t.unit);
        } else {
            ESP_LOGI(TAG, "Alarm ended: %s back to %.2f %s (%s %.1f %s) after %lld s", t.name, e.reading, t.unit,
                     SIDE[e.side], limit, t.unit, static_cast<long long>(e.duration_ms / 1000));
        }
    }
}

bool acknowledge(const char *source)
{
    int count;
    {
        Lock lock;
        count = s_engine->acknowledge();
        follow_alarms();
    }
    if (count > 0) {
        ESP_LOGI(TAG, "%d alarm(s) acknowledged (%s)", count, source);
    }
    return count > 0;
}

View view()
{
    View out;
    Lock lock;
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        for (size_t s = 0; s < ALARM_SIDES; s++) {
            const AlarmEngine::Alarm &a = s_engine->alarm(v, s);
            if (a.active && !a.acknowledged) {
                out.mark[v] = Mark::BLINK;
                out.unacknowledged = true;
            } else if (a.active && out.mark[v] == Mark::NONE) {
                out.mark[v] = Mark::ACKNOWLEDGED;
            }
        }
    }
    return out;
}

int json(char *buf, size_t len)
{
    Lock lock;
    const int64_t now = now_ms();
    int n = snprintf(buf, len, "[");
    const char *comma = "";
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        for (size_t s = 0; s < ALARM_SIDES; s++) {
            const AlarmEngine::Alarm &a = s_engine->alarm(v, s);
            if (a.active && static_cast<size_t>(n) < len) {
                n += snprintf(buf + n, len - n,
                              "%s{\"value\":\"%s\",\"side\":\"%s\",\"limit\":%.1f,\"active_s\":%lld,"
                              "\"acknowledged\":%s}",
                              comma, TEXT[v].key, SIDE[s], s_engine->limits().at[v][s],
                              static_cast<long long>((now - a.since_ms) / 1000), a.acknowledged ? "true" : "false");
                comma = ",";
            }
        }
    }
    if (static_cast<size_t>(n) < len) {
        n += snprintf(buf + n, len - n, "]");
    }
    return n;
}

void print_status()
{
    settings::print_alarm_limits("Alarm limits: ");
    AlarmEngine::Alarm active[ALARM_VALUES][ALARM_SIDES];
    {
        Lock lock;
        for (size_t v = 0; v < ALARM_VALUES; v++) {
            for (size_t s = 0; s < ALARM_SIDES; s++) {
                active[v][s] = s_engine->alarm(v, s);
            }
        }
    }
    const int64_t now = now_ms();
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        for (size_t s = 0; s < ALARM_SIDES; s++) {
            if (active[v][s].active) {
                printf("Alarm active: %s %s the %s for %lld s, %s\n", TEXT[v].name, s == ALARM_MAX ? "above" : "below",
                       SIDE[s], static_cast<long long>((now - active[v][s].since_ms) / 1000),
                       active[v][s].acknowledged ? "acknowledged" : "not acknowledged");
            }
        }
    }
    if (s_beep_timer != nullptr) {
        printf("Buzzer: GPIO %d, active %s\n", static_cast<int>(config::BUZZER_PIN),
               config::BUZZER_ACTIVE_LOW ? "low" : "high");
    } else {
        printf("Buzzer: off\n");
    }
}

esp_err_t register_console_command()
{
    esp_console_cmd_t cmd = {};
    cmd.command = "alarm";
    cmd.help = "Local alarm: 'alarm' shows the limits and the active alarms, 'alarm test' sounds the buzzer once";
    cmd.hint = "[test]";
    cmd.func = cmd_alarm;
    return esp_console_cmd_register(&cmd);
}

}  // namespace alarms
