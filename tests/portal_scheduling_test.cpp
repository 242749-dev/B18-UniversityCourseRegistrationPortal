#include "student_portal/scheduling.h"

#include <iostream>

namespace {

using namespace b18::portal;

bool check(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
    }
    return condition;
}

} // namespace

int main()
{
    const Clock::time_point zero{};
    const Job first{{}, zero, Milliseconds{70}};
    const Job later{{}, zero + Milliseconds{10}, Milliseconds{15}};
    const Job tied{{}, zero + Milliseconds{10}, Milliseconds{15}};
    const std::vector<Job> queue{first, later, tied, {{}, zero + Milliseconds{12}, Milliseconds{40}}};
    const bool orderOk = check(selectJob(queue, Policy::Fcfs) == 0, "FCFS must choose the earliest arrival")
        && check(selectJob(queue, Policy::Sjf) == 1, "SJF must choose the shortest ready job with stable ties")
        && check(selectJob({later, first}, Policy::Fcfs) == 1, "FCFS must use arrival information")
        && check(selectJob({tied, {{}, zero, Milliseconds{15}}}, Policy::Sjf) == 1,
                 "SJF must break service ties by arrival");

    Measurements fcfs;
    fcfs.record(first, zero, zero + Milliseconds{70});
    fcfs.record(later, zero + Milliseconds{70}, zero + Milliseconds{85});
    const auto metrics = fcfs.metrics();
    const auto empty = Measurements{}.metrics();
    const bool metricsOk = check(metrics.meanWaitingUs == 30000, "Mean waiting time is incorrect")
        && check(metrics.meanTurnaroundUs == 72500, "Mean turnaround time is incorrect")
        && check(metrics.throughputMilliPerSecond == 23529, "Throughput is incorrect")
        && check(empty.meanWaitingUs == 0 && empty.meanTurnaroundUs == 0
                     && empty.throughputMilliPerSecond == 0,
                 "An empty workload must produce zero metrics");
    return orderOk && metricsOk ? 0 : 1;
}
