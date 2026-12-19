#include "timetable_clash_checker/timetable.h"

using namespace b18;
using namespace b18::clash;

int main()
{
    if (!overlaps({1, 10, 50}, {1, 20, 30}) || overlaps({1, 10, 20}, {1, 20, 30})
        || overlaps({1, 10, 50}, {2, 10, 50})) return 1;

    for (auto policy : {Policy::Fifo, Policy::Lru}) {
        Cache cache(policy, 2);
        for (Id student : {1, 2, 1, 3, 1}) {
            cache.lookup(student, [] { return Schedule{}; });
        }
        auto stats = cache.metrics();
        const Id hits = policy == Policy::Fifo ? 1 : 2;
        if (stats.hits != hits || stats.misses != 5 - hits || stats.faults() != stats.misses
            || stats.rate() != hits * 20) return 2;

        Timetable table;
        table.resetCache(policy);
        auto reserve = [&](Id request, Id student, Id course) {
            return table.reserve({ipc::MessageType::RegistrationRequest, ipc::ValidationStatus::Pending,
                                  ipc::AllocationStatus::Pending, request, student, course});
        };
        if (reserve(1, 42, 101) || reserve(2, 42, 103) || reserve(3, 42, 104)
            || reserve(4, 42, 101) || reserve(5, 42, 102) != 101) return 3;
        for (Id id = 6; id < 12; ++id) {
            if (reserve(id, id, 102)) return 4;
        }
        if (reserve(12, 42, 102) != 101) return 5;
        table.resetCache(policy);
        if (reserve(13, 42, 102) != 101) return 6;
        table.settle({ipc::MessageType::AllocationResult, ipc::ValidationStatus::Clear,
                      ipc::AllocationStatus::Waitlisted, 6, 6, 102});
        if (reserve(14, 6, 101)) return 7;
        if (reserve(15, 16, 101) || reserve(16, 16, 101)) return 9;
        auto settle = [&](Id request, Id student, ipc::AllocationStatus allocation) {
            table.settle({ipc::MessageType::AllocationResult, ipc::ValidationStatus::Clear,
                          allocation, request, student, 101});
        };
        settle(15, 16, ipc::AllocationStatus::Waitlisted);
        settle(16, 17, ipc::AllocationStatus::Waitlisted); // Mismatched student
        table.resetCache(policy);
        if (reserve(17, 16, 102) != 101) return 10;
        settle(16, 16, ipc::AllocationStatus::Waitlisted);
        if (reserve(18, 16, 102)) return 11;
        settle(1, 42, ipc::AllocationStatus::Allocated);
        settle(4, 42, ipc::AllocationStatus::Waitlisted);
        if (reserve(19, 42, 102) != 101) return 12;
        for (int capacity = 1; capacity <= 6; ++capacity) {
            const auto sample = benchmark(policy, capacity);
            if (sample.hits + sample.misses != 24 || sample.faults() != sample.misses) return 8;
        }
    }
}
