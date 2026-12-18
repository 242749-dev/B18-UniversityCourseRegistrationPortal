#ifndef B18_PORTAL_CONTROL_H
#define B18_PORTAL_CONTROL_H

#include "ipc/message.h"

#include <algorithm>
#include <array>
#include <optional>

namespace b18::portal {

// Control frames share the pipe with unchanged B18P registration/result frames.
enum class ControlType : std::uint8_t {
    SetPolicy = 1, Compare = 2, Stats = 3, Serviced = 4, Forwarded = 5,
    Rejected = 6, Notice = 7, Comparison = 8
};

enum class Notice : std::uint8_t {
    BadGuiFrame = 1, BadSeatFrame, UnknownResult, ClashUnavailable,
    SeatDisconnected, ComparisonQueued, ComparisonAlreadyQueued, DuplicateRequest
};

enum Activity : std::uint8_t {
    ReceiverActive = 1, SchedulerBusy = 2, ClashConnected = 4, SeatPeerSeen = 8
};

struct Control {
    ControlType type;
    std::uint8_t detail = 0;
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};

inline constexpr std::array<std::uint8_t, 5> controlHeader{{'B', '1', '8', 'T', 1}};

inline ipc::Frame encodeControl(const Control& control)
{
    ipc::Frame frame{};
    std::copy(controlHeader.begin(), controlHeader.end(), frame.begin());
    frame[5] = static_cast<std::uint8_t>(control.type);
    frame[6] = control.detail;
    const std::array<std::uint64_t, 3> values{{control.first, control.second, control.third}};
    for (std::size_t field = 0; field < values.size(); ++field) {
        for (std::size_t byte = 0; byte < 8; ++byte) {
            frame[8 + field * 8 + byte] = static_cast<std::uint8_t>(values[field] >> (56 - byte * 8));
        }
    }
    return frame;
}

inline std::optional<Control> decodeControl(const ipc::Frame& frame)
{
    if (!std::equal(controlHeader.begin(), controlHeader.end(), frame.begin())
        || frame[7] != 0 || frame[5] < 1 || frame[5] > 8) {
        return std::nullopt;
    }

    std::array<std::uint64_t, 3> values{};
    for (std::size_t field = 0; field < values.size(); ++field) {
        for (std::size_t byte = 0; byte < 8; ++byte) {
            values[field] = (values[field] << 8) | frame[8 + field * 8 + byte];
        }
    }
    return Control{static_cast<ControlType>(frame[5]), frame[6], values[0], values[1], values[2]};
}

} // namespace b18::portal

#endif
