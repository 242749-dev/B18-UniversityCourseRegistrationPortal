#include "ipc/message.h"

#include <iostream>

namespace {

using namespace b18::ipc;

bool check(bool condition, const char* description)
{
    if (!condition) {
        std::cerr << description << '\n';
    }
    return condition;
}

} // namespace

int main()
{
    using Type = MessageType;
    using Validation = ValidationStatus;
    using Allocation = AllocationStatus;

    const Message request{
        Type::RegistrationRequest, Validation::Pending, Allocation::Pending,
        0x0102030405060708ULL, 0x1112131415161718ULL, 0x2122232425262728ULL
    };
    const Frame expected{{
        'B', '1', '8', 'P', 1, 1, 0, 0,
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
        0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28
    }};
    const auto frame = encode(request);
    if (!check(frame && *frame == expected, "Registration frame differs from the wire format")) {
        return 1;
    }

    const Message accepted[] = {
        request,
        {Type::ValidationResult, Validation::Clear, Allocation::Pending, 1, 2, 3},
        {Type::ValidationResult, Validation::Clash, Allocation::Pending, 1, 2, 3},
        {Type::AllocationResult, Validation::Clear, Allocation::Allocated, 1, 2, 3},
        {Type::AllocationResult, Validation::Clear, Allocation::Waitlisted, 1, 2, 3},
        {Type::AllocationResult, Validation::Clash, Allocation::Skipped, 1, 2, 3},
        {Type::RemovalRequest, Validation::Pending, Allocation::Allocated, 1, 2, 3},
        {Type::RemovalRequest, Validation::Pending, Allocation::Waitlisted, 1, 2, 3},
        {Type::RegistrationUpdate, Validation::Clear, Allocation::Allocated, 1, 2, 3},
        {Type::RegistrationUpdate, Validation::Clear, Allocation::Cancelled, 1, 2, 3},
        {Type::RegistrationUpdate, Validation::Clear, Allocation::LeftWaitlist, 1, 2, 3},
        {Type::RegistrationUpdate, Validation::Clear, Allocation::RemovalRejected, 1, 2, 3},
        {Type::TimetableRelease, Validation::Pending, Allocation::Pending, 1, 2, 3},
        {Type::PromotionRequest, Validation::Pending, Allocation::Pending, 1, 2, 3},
        {Type::PromotionValidation, Validation::Clash, Allocation::Pending, 1, 2, 3},
        {Type::PromotionSettlement, Validation::Clear, Allocation::Allocated, 1, 2, 3},
        {Type::PromotionSettlement, Validation::Clear, Allocation::Waitlisted, 1, 2, 3}
    };
    for (const auto& message : accepted) {
        const auto encoded = encode(message);
        const auto decoded = encoded ? decode(*encoded) : std::nullopt;
        if (!check(decoded && decoded->type == message.type
                       && decoded->validation == message.validation
                       && decoded->allocation == message.allocation
                       && decoded->requestId == message.requestId
                       && decoded->studentId == message.studentId
                       && decoded->courseId == message.courseId,
                   "Valid message did not round-trip")) {
            return 1;
        }
    }

    for (const auto offset : {0, 4, 5, 6, 7}) {
        auto invalid = expected;
        invalid[offset] = 0xff;
        if (!check(!decode(invalid), "Invalid header or status field was accepted")) {
            return 1;
        }
    }

    auto invalid = request;
    invalid.studentId = 0;
    if (!check(!encode(invalid), "Zero student ID was accepted")) {
        return 1;
    }

    invalid = {Type::AllocationResult, Validation::Clash, Allocation::Allocated, 1, 2, 3};
    if (!check(!encode(invalid), "Clashing request was accepted as allocated")) {
        return 1;
    }
    invalid = {Type::RemovalRequest, Validation::Pending, Allocation::Cancelled, 1, 2, 3};
    if (!check(!encode(invalid), "A removal request accepted a terminal outcome")) {
        return 1;
    }
    invalid = {Type::PromotionSettlement, Validation::Clash, Allocation::Allocated, 1, 2, 3};
    return check(!encode(invalid), "Clashing promotion was accepted as allocated") ? 0 : 1;
}
