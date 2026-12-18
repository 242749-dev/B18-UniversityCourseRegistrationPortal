#ifndef B18_PORTAL_SCHEDULING_H
#define B18_PORTAL_SCHEDULING_H

#include "ipc/message.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <vector>

namespace b18::portal {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

enum class Policy : std::uint8_t { Fcfs, Sjf };

struct Course {
    std::uint64_t id;
    const char* name;
    Milliseconds service;
};

inline constexpr std::array<Course, 4> courses{{
    {101, "CS-325L · Operating Systems Lab", Milliseconds{40}},
    {102, "CS-313 · Database Systems", Milliseconds{15}},
    {103, "CS-321 · Computer Networks", Milliseconds{70}},
    {104, "CS-323 · Software Engineering", Milliseconds{25}}
}};

struct Job {
    ipc::Message request;
    Clock::time_point arrival;
    Milliseconds service;
};

const Course* findCourse(std::uint64_t id);
std::size_t selectJob(const std::vector<Job>& ready, Policy policy);

struct Metrics {
    std::uint64_t meanWaitingUs;
    std::uint64_t meanTurnaroundUs;
    std::uint64_t throughputMilliPerSecond;
};

class Measurements {
public:
    void record(const Job& job, Clock::time_point start, Clock::time_point finish);
    Metrics metrics() const;

private:
    Clock::time_point firstArrival_{};
    Clock::time_point lastFinish_{};
    std::uint64_t waitingUs_ = 0;
    std::uint64_t turnaroundUs_ = 0;
    std::uint64_t count_ = 0;
};

std::uint64_t microseconds(Clock::duration duration);

} // namespace b18::portal

#endif
