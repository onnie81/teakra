#pragma once

#include <functional>
#include <utility>
#include "common_types.h"
#include "state.h"

namespace Teakra {

class Timer {
public:
    enum class CountMode : u16 {
        Single = 0,
        AutoRestart = 1,
        FreeRunning = 2,
        EventCount = 3,
    };

    void Reset();

    void Restart();
    void TickEvent();

    void Tick(u64 ticks);
    u64 GetMaxSkip() const;
    void Skip(u64 ticks);

    u16 update_mmio = 0;
    u16 pause = 0;
    CountMode count_mode = CountMode::Single;
    u16 scale = 0;

    u16 start_high = 0;
    u16 start_low = 0;
    u32 counter = 0;
    u16 counter_high = 0;
    u16 counter_low = 0;

    void Serialize(StateWriter& w) const {
        w.Write(update_mmio);
        w.Write(pause);
        w.Write(count_mode);
        w.Write(scale);
        w.Write(start_high);
        w.Write(start_low);
        w.Write(counter);
        w.Write(counter_high);
        w.Write(counter_low);
    }

    void Deserialize(StateReader& r) {
        r.Read(update_mmio);
        r.Read(pause);
        r.Read(count_mode);
        r.Read(scale);
        r.Read(start_high);
        r.Read(start_low);
        r.Read(counter);
        r.Read(counter_high);
        r.Read(counter_low);
    }

    void SetInterruptHandler(std::function<void(u64)> handler) {
        interrupt_handler = std::move(handler);
    }

private:
    std::function<void(u64)> interrupt_handler;

    void UpdateMMIO();

    class TimerTimingCallbacks;
};

} // namespace Teakra
