// The periods in which no reading reached the broker (FR-16.1). Plain logic
// without ESP-IDF, time passed in by the caller; `replay` owns one, protects
// it with a mutex and keeps its gaps in NVS.
//
// Every live data message is one attempt that ends confirmed (PUBACK) or lost
// (not sent, or not confirmed in time). Attempts are judged in the order they
// were made, so a gap runs exactly from the last confirmed reading before a
// lost one to the first one confirmed after it, whatever the order in which
// the confirmations arrive.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

struct Gap {
    int64_t start;  // Unix time of the last reading the broker has, excluded
    int64_t end;    // of the first one it has again, excluded
};

template <size_t MAX_GAPS, size_t MAX_PENDING = 64, size_t EARLY = 8>
class GapTracker {
public:
    // A live message was handed to the client with this message ID, or not
    // sent (id < 0). `t` is the time of its reading, 0 = clock not
    // synchronized: such a reading cannot bound a gap and the history holds
    // no time for it either, so it is ignored.
    void sent(int id, int64_t t, uint32_t now_ms)
    {
        if (t == 0) {
            return;
        }
        if (id < 0 && count_ > 0 && at(count_ - 1).state == LOST) {
            return;  // lost attempts in a row count as one
        }
        if (count_ == MAX_PENDING) {
            at(0).state = LOST;  // cannot wait any longer for the oldest
            settle();
            if (count_ == MAX_PENDING) {
                return;
            }
        }
        Attempt &a = at(count_++);
        a = {t, now_ms, id, id < 0 ? LOST : take_early(id) ? CONFIRMED : WAITING};
        settle();
    }

    // PUBACK of any message. True when it was a live reading. An unknown ID
    // is kept: the confirmation can arrive before publish() returned the ID.
    bool confirmed(int id)
    {
        for (size_t i = 0; i < count_; i++) {
            if (at(i).id == id && at(i).state == WAITING) {
                at(i).state = CONFIRMED;
                settle();
                return true;
            }
        }
        early_[early_next_++ % EARLY] = id;
        return false;
    }

    // True if `id` was confirmed before it was known; forgets it.
    bool take_early(int id)
    {
        for (int &e : early_) {
            if (e == id) {
                e = NONE;
                return true;
            }
        }
        return false;
    }

    // Messages unconfirmed for longer than the client keeps them are lost.
    void expire(uint32_t now_ms, uint32_t timeout_ms)
    {
        for (size_t i = 0; i < count_; i++) {
            if (at(i).state == WAITING && now_ms - at(i).sent_ms >= timeout_ms) {
                at(i).state = LOST;
            }
        }
        settle();
    }

    // A gap that began after `start` and has not ended (restart of the station).
    void open(int64_t start)
    {
        if (!open_ || start < open_start_) {
            open_ = true;
            open_start_ = start;
            changed_ = true;
        }
    }

    // Adds an ended gap. When the table is full, the two gaps closest to each
    // other become one: some readings the broker has are then sent again.
    void add(Gap g)
    {
        if (g.start >= g.end) {
            return;  // the clock was set back
        }
        if (gaps_ == MAX_GAPS) {
            Gap all[MAX_GAPS + 1];
            std::copy(gap_, gap_ + gaps_, all);
            all[gaps_] = g;
            size_t best = 0;
            for (size_t i = 1; i < MAX_GAPS; i++) {
                if (all[i + 1].start - all[i].end < all[best + 1].start - all[best].end) {
                    best = i;
                }
            }
            all[best].end = std::max(all[best].end, all[best + 1].end);
            std::copy(all + best + 2, all + MAX_GAPS + 1, all + best + 1);
            std::copy(all, all + MAX_GAPS, gap_);
        } else {
            gap_[gaps_++] = g;
        }
        changed_ = true;
    }

    void pop_front()
    {
        if (gaps_ > 0) {
            std::copy(gap_ + 1, gap_ + gaps_, gap_);
            gaps_--;
            changed_ = true;
        }
    }

    // The readings of the first gap up to `t` have been replayed.
    void advance(int64_t t)
    {
        if (gaps_ > 0 && t > gap_[0].start && t < gap_[0].end) {
            gap_[0].start = t;
        }
    }

    // FR-16.2: the history was erased. An open gap goes on from its last
    // reading: what is stored from now on is still missing at the broker.
    void clear()
    {
        gaps_ = 0;
        changed_ = true;
    }

    size_t gaps() const { return gaps_; }
    const Gap &gap(size_t i) const { return gap_[i]; }
    bool is_open() const { return open_; }
    int64_t open_start() const { return open_start_; }
    int64_t last_confirmed() const { return last_confirmed_; }
    // True once after a gap opened, ended or was removed.
    bool take_changed()
    {
        const bool c = changed_;
        changed_ = false;
        return c;
    }

private:
    enum State : uint8_t { WAITING, CONFIRMED, LOST };
    struct Attempt {
        int64_t t;
        uint32_t sent_ms;
        int id;
        State state;
    };
    static constexpr int NONE = -1;

    Attempt &at(size_t i) { return pending_[(head_ + i) % MAX_PENDING]; }

    // Judges the attempts whose outcome is known, oldest first.
    void settle()
    {
        while (count_ > 0 && at(0).state != WAITING) {
            const Attempt a = at(0);
            head_ = (head_ + 1) % MAX_PENDING;
            count_--;
            if (a.state == LOST) {
                // Without any confirmed reading before, the gap begins with
                // this one (start is excluded, hence 1 s earlier).
                if (!open_) {
                    open(last_confirmed_ != 0 ? last_confirmed_ : a.t - 1);
                }
                continue;
            }
            if (open_) {
                open_ = false;
                changed_ = true;
                add({open_start_, a.t});
            }
            last_confirmed_ = a.t;
        }
    }

    Attempt pending_[MAX_PENDING] = {};
    size_t head_ = 0, count_ = 0;
    int early_[EARLY] = {NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE};
    size_t early_next_ = 0;
    Gap gap_[MAX_GAPS] = {};
    size_t gaps_ = 0;
    bool open_ = false, changed_ = false;
    int64_t open_start_ = 0, last_confirmed_ = 0;
    static_assert(EARLY == 8, "early_ is initialized for 8 entries");
};
