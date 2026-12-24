#pragma once

#include "course_catalog.h"
#include "ipc/message.h"

#include <algorithm>
#include <bitset>
#include <list>
#include <unordered_map>

namespace b18::clash {

using Id = std::uint64_t;
struct Meeting {
    unsigned day, start, end; // Minutes after midnight
};

inline constexpr std::array<Meeting, courses.size()> meetings{{
    {1, 540, 630}, {1, 600, 690}, {2, 540, 630}, {1, 630, 720}
}};

inline bool overlaps(Meeting a, Meeting b)
{
    return a.day == b.day && a.start < b.end && b.start < a.end;
}

inline std::size_t indexOf(Id course)
{
    return std::find_if(courses.begin(), courses.end(),
                        [course](const Course& c) { return c.id == course; }) - courses.begin();
}

enum class Policy { Fifo, Lru };
using Schedule = std::bitset<courses.size()>;

struct Metrics {
    Id hits = 0, misses = 0;
    Id faults() const { return misses; }
    double rate() const { return hits + misses ? 100.0 * hits / (hits + misses) : 0; }
};

class Cache {
public:
    Cache(Policy policy, std::size_t capacity) : policy_(policy), capacity_(capacity) {}

    template<class Loader>
    Schedule lookup(Id student, Loader load)
    {
        auto found = find(student);
        if (found != pages_.end()) {
            ++metrics_.hits;
            if (policy_ == Policy::Lru) {
                pages_.splice(pages_.end(), pages_, found);
            }
            return found->schedule;
        }
        ++metrics_.misses;
        const auto schedule = load();
        if (capacity_) {
            if (pages_.size() == capacity_) {
                pages_.pop_front();
            }
            pages_.push_back({student, schedule});
        }
        return schedule;
    }

    void update(Id student, Schedule schedule)
    {
        auto found = find(student);
        if (found != pages_.end()) {
            found->schedule = schedule;
        }
    }

    Metrics metrics() const { return metrics_; }

private:
    struct Page { Id student; Schedule schedule; };
    std::list<Page>::iterator find(Id student)
    {
        return std::find_if(pages_.begin(), pages_.end(),
                            [student](const Page& p) { return p.student == student; });
    }

    Policy policy_;
    std::size_t capacity_;
    std::list<Page> pages_;
    Metrics metrics_;
};

inline Metrics benchmark(Policy policy, std::size_t capacity)
{
    Cache cache(policy, capacity);
    for (Id student : {1,2,1,3,1,4,2,1,5,1,2,3,4,5,1,2,1,6,1,2,3,1,2,4}) {
        cache.lookup(student, [] { return Schedule{}; });
    }
    return cache.metrics();
}

class Timetable {
public:
    void resetCache(Policy policy) { cache_ = Cache(policy, 3); }
    Metrics metrics() const { return cache_.metrics(); }

    // Reserve immediately so two outstanding requests cannot both clear an overlap.
    Id reserve(const ipc::Message& request)
    {
        const auto student = request.studentId;
        auto& registrations = registrations_[student];
        auto schedule = cache_.lookup(student, [&] { return registrations.reserved; });
        const auto index = indexOf(request.courseId);
        for (std::size_t i = 0; i < courses.size(); ++i) {
            if (i != index && schedule[i] && overlaps(meetings[i], meetings[index])) {
                return courses[i].id;
            }
        }
        if (pending_.emplace(request.requestId, request).second) {
            ++registrations.pending[index];
            registrations.reserved.set(index);
            cache_.update(student, registrations.reserved);
        }
        return 0;
    }

    void settle(const ipc::Message& result)
    {
        auto it = pending_.find(result.requestId);
        if (it == pending_.end() || it->second.studentId != result.studentId
            || it->second.courseId != result.courseId || result.validation != ipc::ValidationStatus::Clear) {
            return;
        }
        auto& registrations = registrations_.at(result.studentId);
        const auto index = indexOf(result.courseId);
        if (result.allocation == ipc::AllocationStatus::Allocated) {
            registrations.allocated.set(index);
        }
        if (--registrations.pending[index] == 0 && !registrations.allocated[index]) {
            registrations.reserved.reset(index);
            cache_.update(result.studentId, registrations.reserved);
        }
        pending_.erase(it);
    }

    void release(const ipc::Message& request)
    {
        const auto found = registrations_.find(request.studentId);
        if (found == registrations_.end()) {
            return;
        }
        auto& registrations = found->second;
        const auto index = indexOf(request.courseId);
        registrations.allocated.reset(index);
        if (registrations.pending[index] == 0) {
            registrations.reserved.reset(index);
            cache_.update(request.studentId, registrations.reserved);
        }
    }

private:
    struct Registrations {
        Schedule reserved;
        Schedule allocated;
        std::array<std::size_t, courses.size()> pending{};
    };

    Cache cache_{Policy::Fifo, 3};
    std::unordered_map<Id, Registrations> registrations_;
    std::unordered_map<Id, ipc::Message> pending_;
};

} // namespace b18::clash
