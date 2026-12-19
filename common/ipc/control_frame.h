#ifndef B18_IPC_CONTROL_FRAME_H
#define B18_IPC_CONTROL_FRAME_H

#include "ipc/message.h"

#include <algorithm>

namespace b18::ipc {

// Worker-specific control protocols share the 32-byte B18 frame layout.
template<class Control>
Frame encodeControl(const Control& control, const std::array<std::uint8_t, 5>& header)
{
    Frame frame{};
    std::copy(header.begin(), header.end(), frame.begin());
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

template<class Control>
std::optional<Control> decodeControl(const Frame& frame, const std::array<std::uint8_t, 5>& header,
                                     std::uint8_t maxType)
{
    if (!std::equal(header.begin(), header.end(), frame.begin())
        || frame[7] != 0 || frame[5] < 1 || frame[5] > maxType) {
        return std::nullopt;
    }

    std::array<std::uint64_t, 3> values{};
    for (std::size_t field = 0; field < values.size(); ++field) {
        for (std::size_t byte = 0; byte < 8; ++byte) {
            values[field] = (values[field] << 8) | frame[8 + field * 8 + byte];
        }
    }
    return Control{static_cast<decltype(Control::type)>(frame[5]), frame[6], values[0], values[1], values[2]};
}

} // namespace b18::ipc

#endif
