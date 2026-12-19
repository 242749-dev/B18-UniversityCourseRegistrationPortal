#ifndef B18_SEAT_ALLOCATOR_SCHEDULING_H
#define B18_SEAT_ALLOCATOR_SCHEDULING_H

#include "course_catalog.h"
#include "ipc/message.h"

#include <algorithm>
#include <deque>

namespace b18::seat {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
enum class Policy : std::uint8_t { Priority, RoundRobin };

struct CourseRules {
    std::uint64_t capacity;
    unsigned priority;
    Milliseconds service;
};

inline constexpr std::array<CourseRules, courses.size()> rules{{
    {10, 2, Milliseconds{12}},
    {12, 1, Milliseconds{7}},
    {8, 3, Milliseconds{18}},
    {14, 2, Milliseconds{10}}
}};
inline constexpr Milliseconds quantum{4};

inline std::size_t courseIndex(std::uint64_t id)
{
    const auto found = std::find_if(courses.begin(), courses.end(), [id](const Course& course) {
        return course.id == id;
    });
    return static_cast<std::size_t>(found - courses.begin());
}

struct Job {
    ipc::Message request;
    std::size_t course;
    Clock::time_point arrival;
    Clock::time_point enteredQueue;
    Milliseconds remaining;
    Clock::duration waiting{};
};

inline Job makeJob(ipc::Message request, std::size_t course, Clock::time_point arrival)
{
    return {request, course, arrival, arrival, rules[course].service};
}

inline Job dispatch(std::deque<Job>& jobs, Policy policy)
{
    auto next = jobs.begin();
    if (policy == Policy::Priority) {
        next = std::max_element(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) {
            return rules[a.course].priority < rules[b.course].priority;
        });
    }
    auto job = *next;
    jobs.erase(next);
    job.waiting += Clock::now() - job.enteredQueue;
    return job;
}

inline Milliseconds slice(const Job& job, Policy policy)
{
    return policy == Policy::RoundRobin ? std::min(quantum, job.remaining) : job.remaining;
}

} // namespace b18::seat

#endif
