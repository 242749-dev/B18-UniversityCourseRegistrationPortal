# Phase 7B allocation metrics

Muhammad Ayan Ali (242746), `242746-source`, Ubuntu user `ayan`.

Both panels show cumulative allocator metrics for the current application session. **Processed** counts every completed allocator job, including timetable skips and repeat registrations that return an existing decision. **Allocated** and **Waitlisted** count new seat and waitlist entries. **Queue** counts jobs in the allocator's scheduling deque, and **Pending** adds the registration currently receiving service. **Peak queue** records the maximum at enqueue time, including between GUI samples. **Mean queue wait** averages time spent queued over all completed jobs and includes wall time spent paused while queued. Round Robin adds the wait across each visit to the queue.

The graphs retain 30 seconds of throughput and queue samples. The allocator normally reports every 300 ms. The rate divides the change in completed jobs by the interval between the allocator's monotonic snapshot timestamps. During a group pause, the rate is zero and the queue graph holds the latest worker sample. Shading marks the pause, and the rate uses a fresh sample interval after resume.

## Reproduce

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
(cd build && ctest -V -R '^allocation_metrics_')
(cd build && ctest --output-on-failure -E '^allocation_metrics_')
```

Each measurement uses a fresh Qt process and three real Linux workers on Ubuntu 20.04.6 LTS with Qt 5.12.8 and two logical CPUs on an Intel Core i7-8665U. Each pair submits the same synthetic student IDs and course sequence through the Registration Surge panel with the default scheduling policies. The paused runs target 10%, 30%, and 55% of resolved requests and hold each pause for at least 450 ms after the workers stop. Qt captures the metrics through the same path used to render both panels.

**Elapsed** runs from selecting **Start surge** until the last submitted request resolves and generation has ended. **Active** subtracts group pause intervals, measured from successful stop dispatch to successful resume dispatch. This is running wall time for the pipeline. Elapsed and active throughput divide resolved requests by their respective durations. Queue wait continues to measure what a queued registration experiences on the wall clock.

## Measured results

| Requests | Run | Elapsed s | Active s | Elapsed requests/s | Active requests/s | Allocated | Waitlisted | Peak queue | Mean queue wait ms |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | Baseline | 4.096 | 4.096 | 24.415 | 24.415 | 44 | 56 | 2 | 4.045 |
| 100 | Paused | 5.273 | 3.905 | 18.966 | 25.608 | 44 | 56 | 2 | 3.472 |
| 500 | Baseline | 19.415 | 19.415 | 25.753 | 25.753 | 44 | 456 | 2 | 2.853 |
| 500 | Paused | 20.656 | 19.294 | 24.206 | 25.915 | 44 | 456 | 3 | 2.654 |
| 1000 | Baseline | 40.008 | 40.008 | 24.995 | 24.995 | 44 | 956 | 5 | 3.115 |
| 1000 | Paused | 41.847 | 40.392 | 23.897 | 24.757 | 44 | 956 | 7 | 5.210 |

Final pending and queue depth were zero in all six runs. Each pause held throughput at zero and the active clock stayed fixed while elapsed time advanced. The Qt timer scheduled for 40 ms fired within 87 ms across all nine holds.

## Pause checkpoints

Triples below show the latest sample before pause, a sample during the confirmed stop, and the first sample with positive throughput after resume. The pre-pause sample can lag the signal boundary, and Qt can drain buffered frames before the confirmed-stop sample. The tests compare two samples during each confirmed stop and require counts and queue depth to hold steady.

| Requests | Target resolved | Processed before / during / after | Queue before / during / after | Requests/s before / during / after |
| ---: | ---: | --- | --- | --- |
| 100 | 10% | 5 / 5 / 26 | 0 / 0 / 0 | 15.94 / 0.00 / 26.07 |
| 100 | 30% | 26 / 26 / 46 | 0 / 0 / 0 | 26.07 / 0.00 / 28.79 |
| 100 | 55% | 54 / 54 / 78 | 0 / 0 / 0 | 28.55 / 0.00 / 27.10 |
| 500 | 10% | 46 / 46 / 58 | 0 / 0 / 0 | 30.66 / 0.00 / 14.82 |
| 500 | 30% | 142 / 142 / 163 | 0 / 0 / 0 | 26.29 / 0.00 / 29.04 |
| 500 | 55% | 274 / 274 / 286 | 0 / 0 / 0 | 26.56 / 0.00 / 26.29 |
| 1000 | 10% | 94 / 122 / 160 | 0 / 0 / 0 | 30.45 / 0.00 / 24.14 |
| 1000 | 30% | 290 / 302 / 374 | 0 / 0 / 0 | 26.11 / 0.00 / 25.20 |
| 1000 | 55% | 549 / 549 / 560 | 0 / 0 / 1 | 5.64 / 0.00 / 20.28 |

## Verification

All 27 CTest cases passed, including the 21 existing tests and six measurement cases. CTest runs each measurement case serially so concurrent tests do not compete with its workload.

Each measurement case matched the Seat Allocator and Student Portal outcome streams, accounted for every request ID exactly once, checked each course against capacity, and verified waitlist positions in decision order. Separate probes checked that a duplicate allocation and a timetable skip raised the processed count without raising the allocation or waitlist totals.

The combined xv6 patch applied to the pinned upstream revision and built both disk images. The one-CPU QEMU smoke run passed `prioritytest`, `quantumtest`, `cpulimittest`, and `forktest`.
