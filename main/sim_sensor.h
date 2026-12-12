// Simulated sensor (FR-15.1, FR-15.2): takes the place of the BME280 when the
// firmware is built with CONFIG_WS_SENSOR_SIMULATED, so a board without any
// sensor can be tested. The values come from a small physical model, so they
// hang together as real weather does: a daily temperature cycle with a slow
// drift, the humidity from a drifting dew point (Magnus, FR-11.3), and a
// sea-level pressure with synoptic waves and the 12 h atmospheric tide.
#pragma once

#include <cstdint>
#include "bme280.h"
#include "esp_err.h"

class SimSensor {
public:
    // Seeds the model from the MAC address, so two boards differ.
    void init(const uint8_t mac[6]);

    // The values at this moment, calibrated nowhere (quality::apply does it,
    // as for the BME280), rounded to the resolution of the BME280 and inside
    // its operating range. Always ESP_OK.
    esp_err_t read(Bme280Data &out);

    // FR-15.1: CRC-32 of the MAC address, the identifier sim-<fingerprint>.
    uint32_t fingerprint() const { return fingerprint_; }

private:
    float gauss();
    float ou_step(float &x, float sigma, float tau_s, float dt);

    uint32_t fingerprint_ = 0;
    uint32_t rng_ = 1;
    int64_t last_us_ = 0;
    float t_drift_ = 0, td_drift_ = 0, p_noise_ = 0, t_noise_ = 0;
    float td_mean_ = 12.0f;
    float phase1_ = 0, phase2_ = 0;
};
