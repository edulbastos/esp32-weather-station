// Local alarm (FR-17.x): the station warns on its display, and with an
// optional buzzer, when a value stays beyond a limit set on the setup page.
// Independent of the network and of the push alerts of the web frontend.
// The decisions are in alarm_engine.h.
#pragma once

#include <cstddef>
#include "alarm_engine.h"
#include "bme280.h"
#include "esp_err.h"

namespace alarms {

// Takes the limits from the settings and sets the buzzer pin to silent. Call
// once, after settings::init() and before the tasks start.
esp_err_t init();

// Judges a valid, calibrated reading; called by taskMeasure. Does nothing in
// setup mode.
void update(const Bme280Data &reading);

// FR-17.4: acknowledges all active alarms and stops the buzzer. `source` is
// for the log. Returns false when there was nothing to acknowledge.
bool acknowledge(const char *source);

// What the display shows.
enum class Mark { NONE, BLINK, ACKNOWLEDGED };
struct View {
    Mark mark[ALARM_VALUES] = {};
    bool unacknowledged = false;
};
View view();

// FR-17.5: the active alarms as a JSON array. Returns the length, like snprintf.
constexpr size_t JSON_BYTES = 480;
int json(char *buf, size_t len);

// The limits, the active alarms and the buzzer, for `sys` and `alarm`.
void print_status();

// Registers the console command `alarm`.
esp_err_t register_console_command();

}  // namespace alarms
