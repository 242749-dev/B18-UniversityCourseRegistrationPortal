# Phase 7D registration surge integration and performance

Muhammad Bilal Nasir (242755) · GitHub `BilalNasir10`

The integration branch starts at `a78a75b`, the verified `origin/main` revision containing all three contributions.

| Phase | Contributor | Technical contribution |
| --- | --- | --- |
| 7A | Muhammad Ahmed Rathore (242749) | Built the Registration Surge generator and controls. The Qt panel submits requests to the regular Student Portal and tracks submitted, resolved, and interrupted work. The worker supervisor manages the shared process group, checks its membership, handles pause and resume, and drains queued submissions on close. [PR #9](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/9) |
| 7B | Muhammad Ayan Ali (242746) | Added allocator snapshots for pending jobs, queue depth and peak, allocated and waitlisted totals, throughput, and mean queue wait. The Seat Allocator and Registration Surge panels share those metrics and their 30-second graphs. The Surge panel also tracks elapsed and active time. [PR #10](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/10) · [Phase 7B measurements](ALLOCATION_METRICS.md) |
| 7C | Muhammad Bilal Nasir (242755) | Added successful and conflicting validation counters, pending requests, checker backlog and peak, mean queue wait, and live throughput. Both validation panels distinguish paused, stale, and live metrics. A monotonic worker timestamp verifies post-resume progress and supports the recovery measurement. [PR #11](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/11) · [Phase 7C measurements](VALIDATION_METRICS.md) |

## Process and data flow

The Qt parent starts the Student Portal as process-group leader. The Seat Allocator and Timetable Clash Checker join that group with `setpgid`. The parent stays in its own group. The checker reserves clear timetables while allocation is pending. The Qt parent routes allocation results back to the checker to settle those reservations.

```mermaid
flowchart LR
    Qt["Qt parent"]
    subgraph workers["Linux worker process group"]
        Portal["Student Portal"]
        Checker["Timetable Clash Checker"]
        Seat["Seat Allocator"]
        Portal -->|Registration FIFO| Checker
        Checker -->|Validation FIFO| Seat
        Seat -->|Allocation FIFO| Portal
    end
    Qt <-->|Control and status pipes| Portal
    Qt <-->|Control and validation metrics pipes| Checker
    Qt <-->|Control and allocation metrics pipes| Seat
```

The pause control verifies the worker PGID, the live child PIDs, and group membership before sending `SIGSTOP` to each verified worker. Linux suspends all threads in those worker processes. The queues and file descriptors retain their state. Qt continues to service controls, consume buffered frames, and accept requests into its submission path. Both metric panels display zero worker throughput during a group pause and retain their latest queue observations. `SIGCONT` continues the same workers, which process queued work and report fresh metrics. The Qt reaper uses `waitpid` to observe stop, continue, and exit events.

Closing the window stops generation and resumes paused workers so submitted requests can finish. The parent then stops and reaps the workers and cleans up the FIFO directory. If a worker exits during a surge, the window accounts for interrupted requests and disables new submissions.

## Experiment protocol

- Each trial used a fresh offscreen Qt application with the Registration Surge tab selected and all three Linux workers running. Runs executed serially on Ubuntu 20.04.6 LTS with Qt 5.12.8, GCC 9.4.0, and two logical CPUs on an Intel Core i7-8665U.
- For each of 100, 500, and 1,000 requests, three trials paired a baseline with a paused run. The baseline ran first in trials 1 and 3 and second in trial 2. After a command session ended partway through trial 2, the entire second trial was restarted for the recorded comparison. Fresh sessions give each pair the same synthetic student IDs, starting at 2⁶³, and the same repeating course sequence 101, 102, 103, 104. Defaults were FCFS portal scheduling, FIFO timetable caching, and Priority seat scheduling. Qt generated up to 16 requests per 10 ms timer tick.
- The paused runs used the same three checkpoints at 10%, 30%, and 55% of portal resolutions. Each group stop was confirmed through `/proc` and held for at least 450 ms. The fixture allowed buffered IPC frames to arrive, then checked that both worker counters, the two queue depths, and the active clock stayed fixed. A 40 ms Qt timer measured how promptly the event loop ran during each pause.
- **Elapsed time** runs from starting the surge through the last portal resolution. **Active time** subtracts the group pause intervals and measures wall time for the running pipeline. **Overall throughput** divides all resolved requests by elapsed time, including pauses.
- **Allocation and validation throughput** divide completed stage decisions by the wall time from the test’s start action to the corresponding panel’s first sample reporting the final count. This includes upstream waiting, pause time and worker-to-Qt reporting delay. The live panels independently report rates across adjacent worker snapshot intervals. **Peak queue and backlog** come from the workers’ session high-water counters.
- **Allocation recovery** and **registration recovery** measure from the resume action to the first seat outcome and first portal resolution received after resume, respectively. **Validation recovery** uses the checker’s first Qt snapshot confirming a check timestamped after resume. The three observations include Qt delivery. The seat and portal results travel over separate pipes, so Qt can observe them in either order. The fixture also requires both live throughput rates to turn positive after each resume.

## Reproduce

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
python3 -B tests/surge_experiment.py build/b18_registration_surge_test /tmp/b18-surge-experiment
gnuplot -c docs/surge-integration/throughput.gp /tmp/b18-surge-experiment/trials.csv /tmp/b18-surge-experiment/throughput.png
(cd build && ctest --output-on-failure)
```

Run the experiment and CTest commands separately to keep their workloads isolated. Pass `--trial 1`, `--trial 2`, or `--trial 3` with a separate output directory to reproduce one set of pairs.

## Measured results

Each row summarizes three runs. The overall throughput column shows the mean and observed range. Queue and backlog columns show the range of worker peaks across the three trials.

| Requests | Mode | Elapsed s | Active s | Overall req/s (range) | Allocation req/s | Validation req/s | Peak allocation queue | Peak validation backlog |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | Baseline | 3.839 | 3.839 | 26.05 (25.95–26.18) | 25.89 | 26.00 | 2 | 2 |
| 100 | Paused | 5.194 | 3.832 | 19.26 (18.80–19.50) | 18.69 | 19.22 | 2 | 2 |
| 500 | Baseline | 19.404 | 19.404 | 25.79 (24.76–26.31) | 25.61 | 25.71 | 2–4 | 2–4 |
| 500 | Paused | 20.643 | 19.271 | 24.23 (23.72–24.57) | 24.10 | 24.15 | 2–4 | 2–3 |
| 1,000 | Baseline | 38.746 | 38.746 | 25.81 (25.55–26.04) | 25.66 | 25.78 | 3–5 | 2–3 |
| 1,000 | Paused | 40.134 | 38.759 | 24.92 (24.49–25.32) | 24.87 | 24.90 | 2–4 | 2–4 |

![Comparison of overall registration throughput for 100, 500 and 1,000 requests in baseline and paused runs](docs/surge-integration/throughput.png)

Pause/resume lowered mean overall throughput by 26.1% at 100 requests, 6.1% at 500, and 3.4% at 1,000. The measured pause intervals totaled 1.357–1.398 s per paused run. For each size and mode, the sample standard deviation was at most 3.47% of the mean overall throughput. These statistics describe the three observed trials per condition.

## Recovery and responsiveness

Each size contributed nine pauses. Recovery values are means followed by the observed minimum and maximum. The GUI column shows the latest firing time for the 40 ms Qt timer after the confirmed stop.

| Requests | Allocation recovery ms (range) | Validation recovery ms (range) | Registration recovery ms (range) | Latest GUI timer ms |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 34.6 (3.6–65.5) | 110.5 (106.8–125.8) | 32.9 (3.5–65.3) | 46 |
| 500 | 38.4 (4.5–69.2) | 110.1 (103.4–119.5) | 37.3 (4.3–68.1) | 71 |
| 1,000 | 43.9 (27.3–68.7) | 108.8 (103.2–116.9) | 43.3 (27.1–58.9) | 51 |

[Individual trial measurements (CSV)](docs/surge-integration/trials.csv) · [All 27 pause checkpoints (CSV)](docs/surge-integration/checkpoints.csv)

## Correctness and shutdown

The automated rerun passed 36 of 36 CTest cases across batches. This includes all 35 existing cases and the new `surge_integration` regression.

All 18 measured workloads accounted for 9,600 registrations and finished with zero outstanding registrations, allocation jobs, and validation requests. Each run matched requests and outcomes across the three workers, counted each request ID once, allocated 44 seats within course capacities, and waitlisted the remaining students at the expected per-course positions. All 27 pause checkpoints held both live rates at zero during the confirmed stop and recovered afterward.

The integration regression also rejects an unknown course through the registration interface, checks that a repeat registration leaves the number of allocated seats unchanged, and verifies that an overlapping course yields a skipped allocation. The paused-shutdown regression closes the Qt window with work queued, verifies that both workers report the final drain, and checks that every child is reaped and the FIFO directory is removed.

All four xv6 patches passed the apply check on the pinned upstream revision. The combined patch built both disk images and passed `prioritytest`, `quantumtest`, `cpulimittest`, and `forktest` in one- and two-CPU QEMU guests. The integration branch retains the same xv6 files as the verified base.
