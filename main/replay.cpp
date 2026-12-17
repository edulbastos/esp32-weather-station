#include "replay.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gap_tracker.h"
#include "health.h"
#include "history.h"
#include "identity.h"
#include "nvs.h"
#include "telemetry.h"

static const char *TAG = "replay";

namespace {

constexpr const char *NVS_NAMESPACE = "replay";
constexpr const char *NVS_KEY = "gaps";
constexpr uint8_t STORED_FORMAT = 1;

struct Stored {
    uint8_t format;
    uint8_t count;
    uint8_t open;
    uint8_t reserved[5];
    int64_t open_start;
    Gap gaps[config::REPLAY_MAX_GAPS];
};

// FR-16.1: time of the last confirmed reading; survives a restart without
// power loss. After a power-on it holds garbage, which fails the check.
struct RtcRecord {
    int64_t last_confirmed;
    uint32_t check;
};
constexpr uint32_t RTC_MAGIC = 0x6a9c0de5;
RTC_NOINIT_ATTR RtcRecord s_rtc;

uint32_t rtc_check(int64_t t)
{
    return RTC_MAGIC ^ static_cast<uint32_t>(t) ^ static_cast<uint32_t>(t >> 32) * 31u;
}

// s_lock protects everything below up to the cursor. It is held only for
// moments and never around a call to the MQTT client, the history or NVS:
// the confirmations arrive in the task of the client, which holds its lock.
SemaphoreHandle_t s_lock = nullptr;
GapTracker<config::REPLAY_MAX_GAPS> s_tracker;
bool s_live_ok = false;      // FR-16.4: a live reading confirmed on this connection
int s_wait_id = -1;          // replayed message waiting for its confirmation
bool s_acked = false;
uint32_t s_generation = 0;   // changes when the first gap is another one
uint32_t s_sent = 0;         // readings sent of the first gap
TaskHandle_t s_task = nullptr;

// Only used by taskReplay: where the replay of the first gap goes on.
struct Cursor {
    bool valid;
    uint32_t generation;
    uint32_t seq;        // of the next history record to look at
    int64_t last_time;   // of the last reading sent, for the thinning
};
Cursor s_cursor = {};
TickType_t s_last_save = 0;
bool s_progress = false;  // the first gap advanced since the last save

struct Item {
    uint32_t seq;
    time_t time;
    uint8_t sensor_index;
    char sensor_id[24];
    float temperature_c, humidity_rh, pressure_hpa;
};
Item s_batch[config::REPLAY_BATCH];

class Lock {
public:
    Lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_lock); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
};

uint32_t now_ms() { return pdTICKS_TO_MS(xTaskGetTickCount()); }

// Keeps the last confirmed reading for the next start. Called with s_lock held.
void store_last_confirmed()
{
    const int64_t t = s_tracker.last_confirmed();
    if (t != 0 && t != s_rtc.last_confirmed) {
        s_rtc = {t, rtc_check(t)};
    }
}

void format_time(int64_t t, char *buf, size_t len)
{
    const time_t time = static_cast<time_t>(t);
    struct tm local;
    localtime_r(&time, &local);
    strftime(buf, len, "%Y-%m-%d %H:%M:%S", &local);
}

esp_err_t save(const Stored &stored)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(nvs, NVS_KEY, &stored, sizeof(stored));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

bool load(Stored &stored)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;  // nothing stored yet
    }
    size_t len = sizeof(stored);
    const esp_err_t err = nvs_get_blob(nvs, NVS_KEY, &stored, &len);
    nvs_close(nvs);
    return err == ESP_OK && len == sizeof(stored) && stored.format == STORED_FORMAT &&
           stored.count <= config::REPLAY_MAX_GAPS;
}

// Every second, also while a replay waits: gives up on messages without a
// confirmation, and keeps the gaps in NVS (FR-16.1): at once when one opened,
// ended or was finished, and every REPLAY_SAVE_PERIOD_MS during a replay.
void housekeeping()
{
    Stored stored = {};
    bool changed;
    {
        Lock lock;
        s_tracker.expire(now_ms(), config::REPLAY_ACK_TIMEOUT_MS);
        store_last_confirmed();
        changed = s_tracker.take_changed();
        stored.format = STORED_FORMAT;
        stored.count = static_cast<uint8_t>(s_tracker.gaps());
        stored.open = s_tracker.is_open();
        stored.open_start = s_tracker.is_open() ? s_tracker.open_start() : 0;
        for (size_t i = 0; i < s_tracker.gaps(); i++) {
            stored.gaps[i] = s_tracker.gap(i);
        }
    }
    const TickType_t now = xTaskGetTickCount();
    if (!changed && !(s_progress && now - s_last_save >= pdMS_TO_TICKS(config::REPLAY_SAVE_PERIOD_MS))) {
        return;
    }
    s_last_save = now;
    s_progress = false;
    const esp_err_t err = save(stored);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Gaps not stored: %s", esp_err_to_name(err));  // lost only with the power
    }
    if (changed) {
        char from[24], to[24];
        if (stored.open) {
            format_time(stored.open_start, from, sizeof(from));
            ESP_LOGW(TAG, "Readings are not reaching the broker since %s", from);
        } else if (stored.count > 0) {
            const Gap &g = stored.gaps[stored.count - 1];
            format_time(g.start, from, sizeof(from));
            format_time(g.end, to, sizeof(to));
            ESP_LOGI(TAG, "%u gap(s) to replay, the last one from %s to %s", stored.count, from, to);
        }
    }
}

// Copies the first gap if it may be replayed now.
bool first_gap(Gap &gap, uint32_t &generation)
{
    Lock lock;
    if (!s_live_ok || s_tracker.gaps() == 0) {
        return false;
    }
    gap = s_tracker.gap(0);
    generation = s_generation;
    return true;
}

void finish_gap(const Gap &gap, uint32_t generation)
{
    uint32_t sent;
    {
        Lock lock;
        if (s_generation != generation) {
            return;
        }
        sent = s_sent;
        s_sent = 0;
        s_generation++;
        s_tracker.pop_front();
    }
    char to[24];
    format_time(gap.end, to, sizeof(to));
    ESP_LOGI(TAG, "Replay of the gap until %s finished: %lu reading(s) sent", to, static_cast<unsigned long>(sent));
}

// Waits for the confirmation of message `id`.
bool wait_confirmed(int id, int watch_id)
{
    {
        Lock lock;
        if (s_tracker.take_early(id)) {
            return true;
        }
        s_wait_id = id;
        s_acked = false;
    }
    const uint32_t began = now_ms();
    bool acked = false, connected = true;
    while (!acked && connected && now_ms() - began < config::REPLAY_ACK_TIMEOUT_MS) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(config::REPLAY_CHECK_PERIOD_MS));
        health::alive(watch_id);
        housekeeping();
        Lock lock;
        acked = s_acked;
        connected = s_live_ok;
    }
    Lock lock;
    s_wait_id = -1;
    return acked || s_acked;
}

// FR-16.2: history sequence number of the first reading of the gap.
esp_err_t locate(int64_t start, int64_t end, int watch_id, bool &found)
{
    found = false;
    uint32_t seen = 0;
    return history::visit(0, [&](const history::Entry &e) {
        if (++seen % 1024 == 0) {  // up to 325,120 records: let other tasks run
            health::alive(watch_id);
            vTaskDelay(1);
        }
        if (e.time <= start || e.time >= end) {
            return true;
        }
        s_cursor.seq = e.seq;
        found = true;
        return false;
    });
}

// Reads the next readings to send into s_batch. `done` = none are left after them.
esp_err_t read_batch(int64_t start, int64_t end, size_t &count, bool &done)
{
    // FR-16.2: at most one reading per publish interval. Readings are taken at
    // the measurement interval, so their distance varies by up to that much.
    constexpr int64_t SPACING_S = static_cast<int64_t>(config::MQTT_PUBLISH_PERIOD_MS / 1000) -
                                  static_cast<int64_t>(config::MEASURE_PERIOD_MS / 1000) - 1;
    count = 0;
    done = true;
    int64_t last = s_cursor.last_time;
    return history::visit_from(s_cursor.seq, [&](const history::Entry &e) {
        if (e.time >= end) {
            return false;
        }
        if (count == config::REPLAY_BATCH) {
            done = false;
            return false;
        }
        if (e.time == 0 || e.time <= start || e.sensor_id[0] == '\0' || e.time - last < SPACING_S ||
            strcmp(e.device_id, identity::device_id()) != 0) {
            return true;
        }
        Item &item = s_batch[count++];
        item.seq = e.seq;
        item.time = e.time;
        item.sensor_index = e.sensor_index;
        strlcpy(item.sensor_id, e.sensor_id, sizeof(item.sensor_id));
        item.temperature_c = e.temperature_c;
        item.humidity_rh = e.humidity_rh;
        item.pressure_hpa = e.pressure_hpa;
        last = e.time;
        return true;
    });
}

// Replays the first gap until it is finished or the connection drops; then
// the cursor stays and the next call goes on with the reading not confirmed.
void replay_first_gap(int watch_id)
{
    Gap gap;
    uint32_t generation;
    while (first_gap(gap, generation)) {
        const int64_t start = std::max<int64_t>(gap.start, time(nullptr) - config::REPLAY_MAX_AGE_S);
        if (start >= gap.end) {
            finish_gap(gap, generation);  // older than REPLAY_MAX_AGE_S
            return;
        }
        if (!s_cursor.valid || s_cursor.generation != generation) {
            bool found;
            s_cursor = {};
            const esp_err_t err = locate(start, gap.end, watch_id, found);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "History not readable: %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(config::REPLAY_RETRY_MS));
                return;
            }
            if (!found) {
                finish_gap(gap, generation);
                return;
            }
            s_cursor.valid = true;
            s_cursor.generation = generation;
        }

        size_t count;
        bool done;
        const esp_err_t err = read_batch(start, gap.end, count, done);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "History not readable: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(config::REPLAY_RETRY_MS));
            return;
        }
        for (size_t i = 0; i < count; i++) {
            const Item &item = s_batch[i];
            s_cursor.seq = item.seq;  // goes on here when this one fails
            const TickType_t began = xTaskGetTickCount();
            health::alive(watch_id);
            const Bme280Data data = {item.temperature_c, item.humidity_rh, item.pressure_hpa};
            const int id = telemetry::publish_replayed(data, item.time, item.sensor_index, item.sensor_id);
            if (id < 0 || !wait_confirmed(id, watch_id)) {
                return;
            }
            {
                Lock lock;
                if (s_generation != generation) {
                    return;  // `log clear` meanwhile
                }
                s_tracker.advance(item.time);
                s_sent++;
            }
            s_progress = true;
            s_cursor.last_time = item.time;
            s_cursor.seq = history::next_seq(item.seq);
            // FR-16.4: at most one message per REPLAY_MIN_INTERVAL_MS.
            const TickType_t took = xTaskGetTickCount() - began;
            const TickType_t interval = pdMS_TO_TICKS(config::REPLAY_MIN_INTERVAL_MS);
            if (took < interval) {
                vTaskDelay(interval - took);
            }
        }
        if (done) {
            // The gap may have grown meanwhile by one it was merged with.
            Gap now;
            uint32_t now_generation;
            if (first_gap(now, now_generation) && now_generation == generation && now.end == gap.end) {
                finish_gap(gap, generation);
            }
            return;
        }
    }
}

void taskReplay(void *)
{
    const int watch_id = health::watch("taskReplay", config::REPLAY_CYCLE_MS);  // NFR-2.6
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(config::REPLAY_CHECK_PERIOD_MS));
        health::alive(watch_id);
        housekeeping();
        replay_first_gap(watch_id);
    }
}

}  // namespace

namespace replay {

esp_err_t init()
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    Lock lock;
    Stored stored = {};
    if (load(stored)) {
        for (size_t i = 0; i < stored.count; i++) {
            s_tracker.add(stored.gaps[i]);
        }
        if (stored.open) {
            s_tracker.open(stored.open_start);
        }
    }
    s_tracker.take_changed();  // as stored
    // A restart without power loss: what was measured since the last
    // confirmed reading, also in setup mode (FR-12.2), may be missing.
    if (s_rtc.check == rtc_check(s_rtc.last_confirmed) && s_rtc.last_confirmed > 0) {
        s_tracker.open(s_rtc.last_confirmed);
    }
    return ESP_OK;
}

esp_err_t start()
{
    return xTaskCreate(taskReplay, "taskReplay", config::REPLAY_TASK_STACK, nullptr, config::REPLAY_TASK_PRIO,
                       &s_task) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void on_live(int msg_id, time_t sample_time)
{
    if (s_lock == nullptr) {
        return;
    }
    Lock lock;
    const int64_t before = s_tracker.last_confirmed();
    s_tracker.sent(msg_id, sample_time, now_ms());
    if (msg_id >= 0 && s_tracker.last_confirmed() != before) {
        s_live_ok = true;  // confirmed before this call
    }
    store_last_confirmed();
}

void on_confirmed(int msg_id)
{
    if (s_lock == nullptr) {
        return;
    }
    {
        Lock lock;
        if (msg_id == s_wait_id) {
            s_acked = true;
        } else if (s_tracker.confirmed(msg_id)) {
            s_live_ok = true;
            store_last_confirmed();
        } else {
            return;  // info, status, METAR or health
        }
    }
    if (s_task != nullptr) {
        xTaskNotifyGive(s_task);
    }
}

void on_connection(bool connected)
{
    if (s_lock == nullptr || connected) {
        return;  // connected: wait for a live reading (FR-16.4)
    }
    Lock lock;
    s_live_ok = false;
}

void discard()
{
    if (s_lock == nullptr) {
        return;
    }
    Lock lock;
    s_tracker.clear();
    s_sent = 0;
    s_generation++;
}

void print_status()
{
    if (s_lock == nullptr) {
        return;
    }
    size_t gaps;
    Gap first = {};
    bool open;
    int64_t open_start;
    uint32_t sent;
    {
        Lock lock;
        gaps = s_tracker.gaps();
        if (gaps > 0) {
            first = s_tracker.gap(0);
        }
        open = s_tracker.is_open();
        open_start = s_tracker.open_start();
        sent = s_sent;
    }
    if (s_task == nullptr) {
        printf("Replay: off (no history)\n");
        return;
    }
    char from[24], to[24];
    if (gaps == 0) {
        printf("Replay: no gap waiting");
    } else {
        format_time(first.start, from, sizeof(from));
        format_time(first.end, to, sizeof(to));
        printf("Replay: %u gap(s) waiting, the first from %s to %s, %lu reading(s) of it sent",
               static_cast<unsigned>(gaps), from, to, static_cast<unsigned long>(sent));
    }
    if (open) {
        format_time(open_start, from, sizeof(from));
        printf("; not reaching the broker since %s", from);
    }
    printf("\n");
}

}  // namespace replay
