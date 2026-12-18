// Decides when an alarm starts and ends (FR-17.3) and when the buzzer sounds
// (FR-17.6). Plain logic without ESP-IDF, time passed in by the caller, so it
// can be tested on a PC; `alarms` owns one and protects it with a mutex.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

// The values an alarm can watch (FR-17.1).
enum AlarmValue : size_t { ALARM_TEMPERATURE, ALARM_HUMIDITY, ALARM_PRESSURE, ALARM_VALUES };
enum AlarmSide : size_t { ALARM_MIN, ALARM_MAX, ALARM_SIDES };

// FR-17.2: limits per value and side; NAN = none.
struct AlarmLimits {
    float at[ALARM_VALUES][ALARM_SIDES] = {{NAN, NAN}, {NAN, NAN}, {NAN, NAN}};
    bool any() const
    {
        for (const auto &value : at) {
            if (!std::isnan(value[ALARM_MIN]) || !std::isnan(value[ALARM_MAX])) {
                return true;
            }
        }
        return false;
    }
};

struct AlarmRules {
    int64_t confirm_ms;          // beyond the limit for this long...
    int confirm_readings;        // ...and in at least this many readings
    float margin[ALARM_VALUES];  // back inside by this much ends the alarm
};

class AlarmEngine {
public:
    struct Alarm {
        bool active = false;
        bool acknowledged = false;
        int readings = 0;       // beyond the limit while not active yet
        int64_t since_ms = 0;   // first reading beyond the limit
        int64_t raised_ms = 0;  // when the alarm started
    };
    struct Event {
        AlarmValue value;
        AlarmSide side;
        bool started;         // false = ended
        float reading;
        int64_t duration_ms;  // since the first reading beyond the limit
    };
    static constexpr size_t MAX_EVENTS = static_cast<size_t>(ALARM_VALUES) * ALARM_SIDES;

    AlarmEngine(const AlarmLimits &limits, const AlarmRules &rules) : limits_(limits), rules_(rules) {}

    // Judges one valid reading; failed reads are not passed in, so they
    // neither start nor end an alarm. Returns the number of events.
    size_t update(int64_t now_ms, const float (&reading)[ALARM_VALUES], Event (&events)[MAX_EVENTS])
    {
        size_t n = 0;
        for (size_t v = 0; v < ALARM_VALUES; v++) {
            for (size_t s = 0; s < ALARM_SIDES; s++) {
                const float limit = limits_.at[v][s];
                if (std::isnan(limit) || std::isnan(reading[v])) {
                    continue;
                }
                Alarm &a = alarms_[v][s];
                // With the sign turned for a minimum, "beyond" is always above.
                const float over = s == ALARM_MAX ? reading[v] - limit : limit - reading[v];
                if (a.active) {
                    if (over <= -rules_.margin[v]) {
                        events[n++] = {static_cast<AlarmValue>(v), static_cast<AlarmSide>(s), false, reading[v],
                                       now_ms - a.since_ms};
                        a = {};
                    }
                } else if (over <= 0) {
                    a = {};
                } else {
                    if (a.readings == 0) {
                        a.since_ms = now_ms;
                    }
                    a.readings++;
                    if (a.readings >= rules_.confirm_readings && now_ms - a.since_ms >= rules_.confirm_ms) {
                        a.active = true;
                        a.raised_ms = now_ms;
                        events[n++] = {static_cast<AlarmValue>(v), static_cast<AlarmSide>(s), true, reading[v],
                                       now_ms - a.since_ms};
                    }
                }
            }
        }
        return n;
    }

    // Acknowledges every active alarm; returns how many were not yet.
    int acknowledge()
    {
        int n = 0;
        for (auto &value : alarms_) {
            for (Alarm &a : value) {
                if (a.active && !a.acknowledged) {
                    a.acknowledged = true;
                    n++;
                }
            }
        }
        return n;
    }

    const Alarm &alarm(size_t value, size_t side) const { return alarms_[value][side]; }
    const AlarmLimits &limits() const { return limits_; }

    // Start of the newest alarm not acknowledged, -1 = none.
    int64_t newest_unacknowledged_ms() const
    {
        int64_t newest = -1;
        for (const auto &value : alarms_) {
            for (const Alarm &a : value) {
                if (a.active && !a.acknowledged && a.raised_ms > newest) {
                    newest = a.raised_ms;
                }
            }
        }
        return newest;
    }

private:
    AlarmLimits limits_;
    AlarmRules rules_;
    Alarm alarms_[ALARM_VALUES][ALARM_SIDES];
};

// FR-17.6: groups of `beeps` beeps of `beep_ms`, as long apart, one group
// every `repeat_ms`, until `total_ms`.
struct BeepPattern {
    uint32_t beep_ms;
    uint32_t beeps;
    uint32_t repeat_ms;

    constexpr uint32_t group_ms() const { return (2 * beeps - 1) * beep_ms; }

    // Whether to sound `t` ms after the start; `next_ms` is the time until the
    // next change, 0 = finished.
    bool sound_at(int64_t t, int64_t total_ms, uint32_t &next_ms) const
    {
        if (t < 0 || t >= total_ms) {
            next_ms = 0;
            return false;
        }
        const uint32_t phase = static_cast<uint32_t>(t % repeat_ms);
        const bool in_group = phase < group_ms();
        next_ms = in_group ? beep_ms - phase % beep_ms : repeat_ms - phase;
        if (next_ms > total_ms - t) {
            next_ms = static_cast<uint32_t>(total_ms - t);
        }
        return in_group && phase / beep_ms % 2 == 0;
    }
};
