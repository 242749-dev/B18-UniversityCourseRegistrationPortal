#include "ipc/message.h"

#include <algorithm>
#include <cstddef>

namespace b18::ipc {
namespace {

constexpr std::array<std::uint8_t, 5> header{{'B', '1', '8', 'P', 1}};
constexpr std::size_t typeOffset = 5;
constexpr std::size_t validationOffset = 6;
constexpr std::size_t allocationOffset = 7;
constexpr std::size_t requestOffset = 8;
constexpr std::size_t studentOffset = 16;
constexpr std::size_t courseOffset = 24;

bool isValid(const Message& message)
{
    if (message.requestId == 0 || message.studentId == 0 || message.courseId == 0) {
        return false;
    }

    using V = ValidationStatus;
    using A = AllocationStatus;
    switch (message.type) {
    case MessageType::RegistrationRequest:
        return message.validation == V::Pending && message.allocation == A::Pending;
    case MessageType::ValidationResult:
        return (message.validation == V::Clear || message.validation == V::Clash)
            && message.allocation == A::Pending;
    case MessageType::AllocationResult:
        return (message.validation == V::Clear
                && (message.allocation == A::Allocated || message.allocation == A::Waitlisted))
            || (message.validation == V::Clash && message.allocation == A::Skipped);
    case MessageType::RemovalRequest:
        return message.validation == V::Pending
            && (message.allocation == A::Allocated || message.allocation == A::Waitlisted);
    case MessageType::RegistrationUpdate:
        return message.validation == V::Clear
            && (message.allocation == A::Allocated || message.allocation == A::Cancelled
                || message.allocation == A::LeftWaitlist || message.allocation == A::RemovalRejected);
    case MessageType::TimetableRelease:
    case MessageType::PromotionRequest:
        return message.validation == V::Pending && message.allocation == A::Pending;
    case MessageType::PromotionValidation:
        return (message.validation == V::Clear || message.validation == V::Clash)
            && message.allocation == A::Pending;
    case MessageType::PromotionSettlement:
        return message.validation == V::Clear
            && (message.allocation == A::Allocated || message.allocation == A::Waitlisted);
    }
    return false;
}

void writeId(Frame& frame, std::size_t offset, std::uint64_t value)
{
    for (std::size_t remaining = sizeof(value); remaining > 0; --remaining) {
        frame[offset + remaining - 1] = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

std::uint64_t readId(const Frame& frame, std::size_t offset)
{
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < sizeof(value); ++index) {
        value = (value << 8) | frame[offset + index];
    }
    return value;
}

} // namespace

std::optional<Frame> encode(const Message& message)
{
    if (!isValid(message)) {
        return std::nullopt;
    }

    Frame frame{};
    std::copy(header.begin(), header.end(), frame.begin());
    frame[typeOffset] = static_cast<std::uint8_t>(message.type);
    frame[validationOffset] = static_cast<std::uint8_t>(message.validation);
    frame[allocationOffset] = static_cast<std::uint8_t>(message.allocation);
    writeId(frame, requestOffset, message.requestId);
    writeId(frame, studentOffset, message.studentId);
    writeId(frame, courseOffset, message.courseId);
    return frame;
}

std::optional<Message> decode(const Frame& frame)
{
    if (!std::equal(header.begin(), header.end(), frame.begin())) {
        return std::nullopt;
    }

    const Message message{
        static_cast<MessageType>(frame[typeOffset]),
        static_cast<ValidationStatus>(frame[validationOffset]),
        static_cast<AllocationStatus>(frame[allocationOffset]),
        readId(frame, requestOffset),
        readId(frame, studentOffset),
        readId(frame, courseOffset)
    };
    if (!isValid(message)) {
        return std::nullopt;
    }
    return message;
}

} // namespace b18::ipc
