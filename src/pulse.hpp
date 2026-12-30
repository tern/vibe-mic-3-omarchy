#pragma once
#include <cstdint>
#include <optional>
#include <set>

// Port of Vibe Mic 3 Sources/Core/Pulse.swift (adapted from Misakago/dji-vibe-mic, MIT).
// HID timestamps and host time are monotonic milliseconds.
struct Pulse {
    enum class Edge { None, Down, Tap };

    void reset(int64_t now) {
        active_.clear();
        down_.reset();
        last_ = 0;
        quietUntil_ = now + 430;
        debounceUntil_ = 0;
    }

    Edge receive(uint32_t page, uint32_t usage, bool pressed, int64_t time, int64_t now) {
        if (page != 12 || (usage != 0xe9 && usage != 0xea)) return Edge::None;
        if (time < last_ || time > now + 1 || now - time >= 170) {
            reset(now);
            return Edge::None;
        }
        last_ = time;
        bool wasDown = !active_.empty();
        if (pressed) {
            active_.insert(usage);
        } else {
            active_.erase(usage);
        }
        if (wasDown == !active_.empty()) return Edge::None;

        if (pressed) {
            if (time < quietUntil_) {
                quietUntil_ = time + 430;
                return Edge::None;
            }
            // A duplicate burst must not keep pushing the next valid tap back.
            if (time < debounceUntil_) return Edge::None;
            down_ = time;
            return Edge::Down;
        }
        if (!down_.has_value()) return Edge::None;
        int64_t start = *down_;
        down_.reset();
        if (time - start >= 700) {
            quietUntil_ = time + 430;
            return Edge::None;
        }
        debounceUntil_ = time + 320;
        return Edge::Tap;
    }

private:
    std::set<uint32_t> active_;
    std::optional<int64_t> down_;
    int64_t last_ = 0;
    int64_t quietUntil_ = 0;
    int64_t debounceUntil_ = 0;
};
