#ifndef B18_PORTAL_CONTROL_H
#define B18_PORTAL_CONTROL_H

#include "ipc/control_frame.h"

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
    return ipc::encodeControl(control, controlHeader);
}

inline std::optional<Control> decodeControl(const ipc::Frame& frame)
{
    return ipc::decodeControl<Control>(frame, controlHeader, static_cast<std::uint8_t>(ControlType::Comparison));
}

} // namespace b18::portal

#endif
