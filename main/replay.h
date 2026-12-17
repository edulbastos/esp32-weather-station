// Replay of missed readings (FR-16.1 .. FR-16.5): finds the periods in which
// no reading reached the broker and, once the connection is back, sends the
// readings of those periods from the flash history (taskReplay).
#pragma once

#include <cstddef>
#include <ctime>
#include "esp_err.h"

namespace replay {

// Restores the gaps kept in NVS and the last confirmed reading kept in RTC
// memory. Call before telemetry::start(), which reports to this module.
esp_err_t init();

// Starts taskReplay. Call after history::init() succeeded; without a history
// nothing is replayed and the station works as before (FR-16.4).
esp_err_t start();

// Reports of telemetry: a live data message with the message ID the client
// gave it (< 0 = not sent) and the time of its reading (0 = unknown), the
// confirmation (PUBACK) of any message, and the state of the connection.
void on_live(int msg_id, time_t sample_time);
void on_confirmed(int msg_id);
void on_connection(bool connected);

// FR-16.2: `log clear` erased the readings of the gaps.
void discard();

// FR-16.5: the line for the `sys` console command.
void print_status();

}  // namespace replay
