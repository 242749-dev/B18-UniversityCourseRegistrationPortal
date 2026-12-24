# Phase 7C validation metrics

Muhammad Bilal Nasir (242755) · GitHub `BilalNasir10` · Ubuntu user `bilal`

The Timetable Clash Checker and Registration Surge panels display the same session metrics.

- **Pending** counts requests accepted by the Student Portal that are awaiting a validation result. This includes requests still queued upstream. An interrupted registration leaves this count when the portal accounts for it.
- **Backlog** is the checker worker’s queue depth at the latest snapshot. **Peak backlog** is measured at enqueue time, so it captures short bursts between snapshots.
- **Successful** counts completed checks with a clear timetable. **Rejected conflicts** counts completed checks that found an overlap. Seat allocation and waitlisting follow validation as separate steps.
- **Mean queue wait** averages time from enqueue to the start of validation across successful checks and conflicts. It includes paused time for jobs already in the checker queue.
- **Throughput** divides the change in completed checks by elapsed time between Linux monotonic worker snapshots, normally around 100 ms apart. The graphs display the latest 30 seconds.

During a group pause, throughput drops to zero and the panels hold their last worker counters and backlog. Pending can still grow as the portal submits requests. The panels label outdated worker metrics after 750 ms without a fresh snapshot, mark a stopped pipeline, and draw gaps while worker data is unavailable. A fresh interval after resume supplies the next throughput rate.

**Recovery** is the elapsed time from dispatching the successful group resume to the Qt panel’s first snapshot that confirms a post-resume check. The worker timestamps completed checks so a frame buffered before the pause cannot end recovery. This timing includes the snapshot and GUI delivery delay.

## Reproduce

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
(cd build && ctest --output-on-failure)
(cd build && ctest -V -R '^validation_metrics_[0-9]+_(baseline|paused)$')
```

Each benchmark used a fresh Qt application with the real Student Portal, Seat Allocator and Timetable Clash Checker workers. Baseline and paused runs used identical request counts, synthetic student IDs, course order and default worker policies through the Registration Surge panel. The paused runs requested a group stop after samples reached 10%, 30% and 55% of the target validation count. Each confirmed stop was held for at least 450 ms.

The test host ran Ubuntu 20.04.6 LTS and Qt 5.12.8 with two logical CPUs on an Intel Core i7-8665U. The paired runs executed individually. Elapsed time begins when the test starts the surge and ends at the GUI snapshot that reports the last validation. The whole-run rate includes time paused.

## Measured results

| Requests | Run | Elapsed s | Validations/s | Successful | Rejected conflicts | Peak backlog | Mean queue wait ms |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | Baseline | 4.120 | 24.27 | 100 | 0 | 3 | 0.104 |
| 100 | Paused | 5.242 | 19.08 | 100 | 0 | 2 | 0.592 |
| 500 | Baseline | 19.180 | 26.07 | 500 | 0 | 3 | 0.146 |
| 500 | Paused | 21.011 | 23.80 | 500 | 0 | 3 | 0.843 |
| 1000 | Baseline | 38.874 | 25.72 | 1000 | 0 | 4 | 0.472 |
| 1000 | Paused | 39.542 | 25.29 | 1000 | 0 | 2 | 0.131 |

All six workloads drained to zero pending requests and zero checker backlog. Each run allocated 44 seats and waitlisted the remaining requests. The generated students were unique, so these workloads had no clashes. The concurrent conflict cases below exercise the rejection path.

![Pending requests, checker backlog and validation throughput for the six paired runs](docs/validation-metrics/validation-timelines.png)

[Recorded timeline samples (CSV)](docs/validation-metrics/validation-timelines.csv)

## Pause checkpoints

Each triple shows the last displayed sample before pause, the held worker sample during pause, and the first positive-throughput sample observed after recovery. Pending counts include portal-side work. Qt can consume results that were already buffered when the group stopped. The pause froze worker counters and backlog and held throughput at zero at all nine checkpoints. The first confirmed post-resume validation reached the UI in 105.8–141.4 ms.

| Requests | Target validated | Successful before / during / after | Pending before / during / after | Backlog before / during / after | Validations/s before / during / after | Recovery ms |
| ---: | ---: | --- | --- | --- | --- | ---: |
| 100 | 10% | 10 / 10 / 14 | 90 / 90 / 86 | 0 / 0 / 0 | 39.16 / 0.00 / 38.48 | 113.0 |
| 100 | 30% | 30 / 30 / 34 | 70 / 70 / 66 | 0 / 0 / 0 | 37.51 / 0.00 / 37.69 | 109.3 |
| 100 | 55% | 55 / 55 / 61 | 45 / 42 / 39 | 1 / 1 / 1 | 28.72 / 0.00 / 27.67 | 132.7 |
| 500 | 10% | 50 / 50 / 53 | 450 / 450 / 447 | 0 / 0 / 1 | 38.08 / 0.00 / 29.58 | 118.9 |
| 500 | 30% | 150 / 150 / 154 | 350 / 350 / 346 | 0 / 0 / 0 | 38.42 / 0.00 / 39.42 | 141.4 |
| 500 | 55% | 276 / 276 / 279 | 224 / 224 / 221 | 0 / 0 / 0 | 29.74 / 0.00 / 28.66 | 116.9 |
| 1000 | 10% | 102 / 102 / 106 | 898 / 898 / 894 | 0 / 0 / 0 | 37.42 / 0.00 / 36.43 | 112.0 |
| 1000 | 30% | 300 / 300 / 306 | 698 / 698 / 694 | 0 / 0 / 0 | 19.28 / 0.00 / 38.14 | 120.4 |
| 1000 | 55% | 550 / 550 / 555 | 450 / 448 / 445 | 0 / 0 / 0 | 18.59 / 0.00 / 28.96 | 105.8 |

## Verification

All 35 CTest cases passed across the full run and the allocation follow-up, including 27 existing cases and eight new validation-metrics cases. The workload audit matched the Student Portal and Seat Allocator outcome streams, reconciled each request ID with its validation history, checked the allocated and waitlisted counts against per-course capacity, and verified waitlist positions in order.

The checker regression submitted 64 jobs in one FIFO burst and recorded a peak backlog of 64, with 32 successful checks and 32 clashes. The Qt regression staged two overlapping requests for one student, confirmed a stale interval when the checker stopped reporting, and verified one allocation and one skipped clash after it continued. The suite also covered repeated group pauses, blocked checker heartbeat, checker termination while paused, interrupted-request accounting, duplicate registrations, and graceful shutdown with queued work.

The combined xv6 patch applied to the pinned upstream revision, built both images, and passed `prioritytest`, `quantumtest`, `cpulimittest`, and `forktest` in one- and two-CPU QEMU guests.
