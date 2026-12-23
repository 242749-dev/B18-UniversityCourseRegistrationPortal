#ifndef B18_IPC_MESSAGE_H
#define B18_IPC_MESSAGE_H

#include <array>
#include <cstdint>
#include <optional>

namespace b18::ipc {

enum class MessageType : std::uint8_t {
    RegistrationRequest = 1,
    ValidationResult = 2,
    AllocationResult = 3,
    RemovalRequest,
    RegistrationUpdate,
    TimetableRelease,
    PromotionRequest,
    PromotionValidation,
    PromotionSettlement
};

enum class ValidationStatus : std::uint8_t {
    Pending = 0,
    Clear = 1,
    Clash = 2
};

enum class AllocationStatus : std::uint8_t {
    Pending = 0,
    Allocated = 1,
    Waitlisted = 2,
    Skipped = 3,
    Cancelled,
    LeftWaitlist,
    RemovalRejected
};

struct Message {
    MessageType type;
    ValidationStatus validation;
    AllocationStatus allocation;
    std::uint64_t requestId;
    std::uint64_t studentId;
    std::uint64_t courseId;
};

using Frame = std::array<std::uint8_t, 32>;

std::optional<Frame> encode(const Message& message);
std::optional<Message> decode(const Frame& frame);

} // namespace b18::ipc

#endif
