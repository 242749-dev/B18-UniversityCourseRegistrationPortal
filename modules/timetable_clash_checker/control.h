#pragma once

#include "ipc/control_frame.h"

namespace b18::clash {

enum class Type : std::uint8_t {
    SetPolicy = 1, Stats, Activity, Conflict, Invalid, Backlog, ValidationTotals, ValidationSnapshot
};
enum Activity : std::uint8_t { Receiving = 1, Validating = 2, Connected = 4 };

// A live snapshot sends Backlog, ValidationTotals (clear, clashes, cumulative queue
// wait in ns), then ValidationSnapshot (monotonic time, last check time, peak queue).
// Both timestamps are nanoseconds on Linux's steady clock.

struct Control {
    Type type;
    std::uint8_t detail = 0;
    std::uint64_t first = 0, second = 0, third = 0;
};

inline constexpr std::array<std::uint8_t, 5> header{{'B','1','8','C',1}};

inline ipc::Frame encodeControl(Control control)
{
    return ipc::encodeControl(control, header);
}

inline std::optional<Control> decodeControl(const ipc::Frame& frame)
{
    return ipc::decodeControl<Control>(frame, header, static_cast<std::uint8_t>(Type::ValidationSnapshot));
}

} // namespace b18::clash
