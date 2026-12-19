#ifndef B18_SEAT_ALLOCATOR_CONTROL_H
#define B18_SEAT_ALLOCATOR_CONTROL_H

#include "ipc/control_frame.h"

namespace b18::seat {

enum class ControlType : std::uint8_t {
    SetPolicy = 1, Compare, Stats, CourseStats, Queued, Notice, Comparison, OutputStats, WaitlistPosition,
    AllocationQueue, AllocationTotals
};

enum class Notice : std::uint8_t {
    BadGuiFrame = 1, BadValidationFrame, UnknownCourse, DuplicateRequestId,
    DuplicateRegistration, ClashDisconnected
};

enum Activity : std::uint8_t {
    ReceiverActive = 1, AllocatorBusy = 2, ClashPeerSeen = 4, PortalConnected = 8
};

struct Control {
    ControlType type;
    std::uint8_t detail = 0;
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};

// AllocationQueue extends Stats with the in-service flag, peak depth, and
// monotonic snapshot time in microseconds.
// AllocationTotals completes the snapshot with allocated, waitlisted, and
// cumulative queue wait in microseconds.
inline constexpr std::array<std::uint8_t, 5> controlHeader{{'B', '1', '8', 'S', 1}};

inline ipc::Frame encodeControl(const Control& control)
{
    return ipc::encodeControl(control, controlHeader);
}

inline std::optional<Control> decodeControl(const ipc::Frame& frame)
{
    return ipc::decodeControl<Control>(frame, controlHeader, static_cast<std::uint8_t>(ControlType::AllocationTotals));
}

} // namespace b18::seat

#endif
