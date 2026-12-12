#include "sim_sensor.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include "config.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "net_time.h"
#include "quality.h"

namespace {

constexpr float TWO_PI = 6.2831853f;
constexpr float DAY_S = 86400.0f;

float magnus_rh(float t, float td)
{
    constexpr float B = 17.62f, C = 243.12f;  // as quality::dew_point (FR-11.3)
    return 100.0f * std::exp(B * td / (C + td) - B * t / (C + t));
}

float round_to(float value, float step) { return std::round(value / step) * step; }

}  // namespace

void SimSensor::init(const uint8_t mac[6])
{
    fingerprint_ = esp_rom_crc32_le(0, mac, 6);
    rng_ = fingerprint_ ? fingerprint_ : 1;
    // FR-15.2: the random parts start from the MAC address.
    phase1_ = TWO_PI * (static_cast<float>(rng_ % 1000) / 1000.0f);
    gauss();
    phase2_ = TWO_PI * (static_cast<float>(rng_ % 1000) / 1000.0f);
    td_mean_ = config::SIM_DEW_POINT_C + gauss();  // each board its own climate, about +/-1 degC
    t_drift_ = config::SIM_TEMP_DRIFT_C * gauss();
    td_drift_ = config::SIM_DEW_POINT_DRIFT_C * gauss();
    last_us_ = 0;
}

// xorshift32 and Box-Muller: reproducible per board, no hardware entropy needed.
float SimSensor::gauss()
{
    auto uniform = [this]() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return (static_cast<float>(rng_ >> 8) + 0.5f) / 16777216.0f;  // (0, 1)
    };
    const float u1 = uniform(), u2 = uniform();
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(TWO_PI * u2);
}

// Ornstein-Uhlenbeck step: a random drift around 0 with standard deviation sigma.
float SimSensor::ou_step(float &x, float sigma, float tau_s, float dt)
{
    const float a = std::exp(-dt / tau_s);
    x = x * a + sigma * std::sqrt(1.0f - a * a) * gauss();
    return x;
}

esp_err_t SimSensor::read(Bme280Data &out)
{
    const int64_t now_us = esp_timer_get_time();
    const float dt = last_us_ ? std::max(0.001f, (now_us - last_us_) / 1e6f)
                              : static_cast<float>(config::MEASURE_PERIOD_MS) / 1000.0f;
    last_us_ = now_us;

    // The daily cycle follows the local time once the clock is synchronized,
    // the time since start before (FR-15.2).
    float hour, t_s;
    struct tm local;
    if (net_time::local_time(local)) {
        hour = local.tm_hour + local.tm_min / 60.0f + local.tm_sec / 3600.0f;
        t_s = static_cast<float>(std::fmod(static_cast<double>(time(nullptr)), 30.0 * DAY_S));
    } else {
        t_s = static_cast<float>(now_us / 1000000);
        hour = std::fmod(t_s / 3600.0f, 24.0f);
    }

    const float drift = ou_step(t_drift_, config::SIM_TEMP_DRIFT_C, 2.0f * DAY_S, dt);
    const float td_drift = ou_step(td_drift_, config::SIM_DEW_POINT_DRIFT_C, 1.5f * DAY_S, dt);
    const float p_noise = ou_step(p_noise_, 0.3f, 3600.0f, dt);
    const float t_noise = ou_step(t_noise_, 0.05f, 300.0f, dt);

    // Temperature: maximum at 15:00, minimum at 03:00.
    const float temp = config::SIM_TEMP_MEAN_C +
                       config::SIM_TEMP_AMPLITUDE_C * std::cos(TWO_PI * (hour - 15.0f) / 24.0f) + drift + t_noise;
    // Humidity from the dew point, never above 100 % (the dew point stays below the temperature).
    const float td = std::min(td_mean_ + td_drift, temp - 0.5f);
    const float rh = magnus_rh(temp, td);
    // Sea-level pressure: two synoptic waves and the semidiurnal tide.
    const float msl = config::SIM_PRESSURE_MSL_HPA +
                      config::SIM_WAVE1_HPA * std::sin(TWO_PI * t_s / (3.1f * DAY_S) + phase1_) +
                      config::SIM_WAVE2_HPA * std::sin(TWO_PI * t_s / (4.7f * DAY_S) + phase2_) +
                      config::SIM_TIDE_HPA * std::cos(TWO_PI * (hour - 10.0f) / 12.0f) + p_noise;

    // The BME280 resolution and operating range (FR-1.6); FR-11.2 gives the station pressure.
    out.temperature_c = round_to(std::clamp(temp, config::SENSOR_MIN_TEMP_C, config::SENSOR_MAX_TEMP_C), 0.01f);
    out.humidity_rh = round_to(std::clamp(rh, config::SENSOR_MIN_HUM_RH, config::SENSOR_MAX_HUM_RH), 0.01f);
    out.pressure_hpa = round_to(std::clamp(msl / quality::msl_factor(), config::SENSOR_MIN_PRESS_HPA,
                                           config::SENSOR_MAX_PRESS_HPA), 0.1f);
    return ESP_OK;
}
