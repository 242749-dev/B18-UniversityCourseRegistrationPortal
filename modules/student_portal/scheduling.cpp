#include "scheduling.h"

#include <algorithm>

namespace b18::portal {

const Course* findCourse(std::uint64_t id)
{
    const auto found = std::find_if(courses.begin(), courses.end(), [id](const Course& course) {
        return course.id == id;
    });
    return found == courses.end() ? nullptr : &*found;
}

std::size_t selectJob(const std::vector<Job>& ready, Policy policy)
{
    const auto first = std::min_element(ready.begin(), ready.end(), [policy](const Job& a, const Job& b) {
        if (policy == Policy::Sjf && a.service != b.service) {
            return a.service < b.service;
        }
        return a.arrival < b.arrival;
    });
    return static_cast<std::size_t>(first - ready.begin());
}

std::uint64_t microseconds(Clock::duration duration)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(duration).count());
}

void Measurements::record(const Job& job, Clock::time_point start, Clock::time_point finish)
{
    if (count_ == 0 || job.arrival < firstArrival_) {
        firstArrival_ = job.arrival;
    }
    lastFinish_ = finish;
    waitingUs_ += microseconds(start - job.arrival);
    turnaroundUs_ += microseconds(finish - job.arrival);
    ++count_;
}

Metrics Measurements::metrics() const
{
    if (count_ == 0) {
        return {};
    }
    const auto elapsed = microseconds(lastFinish_ - firstArrival_);
    return {
        waitingUs_ / count_, turnaroundUs_ / count_,
        elapsed == 0 ? 0 : count_ * 1000000000ULL / elapsed
    };
}

} // namespace b18::portal
