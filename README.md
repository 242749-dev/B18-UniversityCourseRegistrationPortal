# B18 University Course Registration Portal

Operating Systems Lab (CS-325L). The Qt Widgets application includes three workers connected by the shared C++17 IPC protocol.

## Build and run

Use Linux, GCC/G++ with C++17 support, CMake 3.16 or later, Qt 5.12 or later with Widgets, and POSIX threads. The default CMake configuration also requires Python 3 for the integration tests. Install the Ubuntu 20.04 packages, then build from the repository root.

```sh
sudo apt update
sudo apt install build-essential cmake qtbase5-dev python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
(cd build && ctest --output-on-failure)
./build/b18_portal
```

CTest configures the Qt tests for offscreen use. To smoke-test the built application without a desktop session, run `QT_QPA_PLATFORM=offscreen ./build/b18_portal --smoke-test`.

Run the application from a desktop session. The Student Portal launches `b18_portal_worker` from the same directory as the Qt executable and displays its PID. Enter a student ID, choose a course, and submit one request or a batch of 2–100 distinct requests for that student and course. Scheduling starts as requests arrive, and FCFS/SJF selection applies to the next job the worker dispatches.

The table records local wait and turnaround times. **Pending integration** means local service finished and the worker is waiting to forward the request. **Awaiting allocation** means the request entered the clash FIFO and still needs a seat result. Completed, rejected, and waiting-list rows reflect a matched seat result or a local request validation failure.

**Run benchmark** measures each policy on the same 12 jobs with a common arrival time and course-based service durations. The graph reports mean waiting time (arrival to service start), mean turnaround (arrival to service completion), and throughput (completed jobs per second from first arrival to last completion). Durations are simulated using timed waits, and the statistics use the worker's monotonic clock. The benchmark stays local to the scheduler and sends no registrations downstream.

CTest covers the Phase 1 IPC format and Qt smoke test, deterministic scheduling and metrics, killed-child reaping, a GUI submission and measured graph, and fixture-based integration. The latter sends 100 registrations through both FIFOs and exercises incomplete frames, malformed results, peer loss and reconnection, and Ctrl+C cleanup. The offscreen widget test writes its measured graph to `build/student-portal-performance.png`.

## Seat Allocator

The Seat Allocator displays the worker PID, thread activity, per-course capacity, request outcomes, and waiting lists. The worker receives validated registrations through `clash_to_seat` and sends the outcomes back to the Student Portal through `seat_to_portal`. Each course has its own one-based waitlist positions. A repeat request retains the original position.

Priority scheduling selects the highest-priority ready course and keeps arrival order among equal priorities. Round Robin rotates ready requests after a 4 ms time slice. Course 101 has 10 seats. Once a course is full, new eligible students join its waiting list. A repeated request ID is ignored, and another request ID for the same student and course reuses that student's current allocation status without consuming another place. A timetable clash is returned as skipped.

Use **Run benchmark** to compare both policies on the same 12 jobs. The graph shows measured mean waiting time across all ready-queue visits, mean turnaround, and throughput using the worker's monotonic clock. Simulated service uses timed waits and leaves live course capacity and waiting lists untouched.

CTest verifies that 100 eligible registrations for course 101 produce 10 allocations and 90 waitlisted requests. It also covers both scheduling orders, duplicate and invalid input, FIFO reconnection, unnamed pipe loss, SIGINT shutdown, and worker failure. The Qt test routes Student Portal submissions through a validation fixture to the Seat Allocator and back, then writes the measured graph to `build/seat-performance.png`.

## Timetable Clash Checker

Submit course 101 and then 102 for the same student to see a clash. The sample timetable uses Monday 09:00–10:30 for 101, Monday 10:00–11:30 for 102, Tuesday 09:00–10:30 for 103 and Monday 10:30–12:00 for 104. Intervals exclude the end time, so 101 and 104 can both register. The checker compares different courses only. Repeat submissions for the same course retain the allocator's duplicate handling.

The validator reserves each clear course in FIFO arrival order under a mutex. An overlapping request is rejected while a reservation is pending or a seat is allocated. A reservation is released after all pending requests for that student and course return waitlisted. The Student Portal relays each matched outcome through Qt to settle the reservation. The application keeps schedules and allocations in memory for one session. If a worker exits, the Student Portal disables submissions and marks outstanding requests interrupted. Restart the application to begin a new session.

Select a registration in the Student Portal to use **Cancel Registration** or **Leave Waitlist**. Cancelling frees the seat and releases the timetable reservation. The allocator rechecks the waitlist in order and promotes the first student with a clear timetable. Students with clashes keep their place. The Student Portal shows updated outcomes and positions, and the Seat Allocator shows current capacity and waiting lists.

The live FIFO or LRU cache holds three student schedules. Switching policies resets the cache and its counters while retaining registrations. A miss loads one page from the backing timetable and counts as one simulated page fault. The graph runs both algorithms on the same fixed 24 student lookups from a cold cache at each capacity from one to six pages. Hover over the chart for the counts. The offscreen end-to-end test saves the graph to `build/clash-performance.png` and verifies the three workers together, including seat counts and clash worker failure.

## Phase 5 integration checks

Run the full suite sequentially with `(cd build && ctest --output-on-failure)` or in parallel with `(cd build && ctest -j 11 --output-on-failure)`. Add `-R 'system_integration|worker_shutdown'` to select the new checks. The three pipeline tests send 100, 500 and 1000 registrations through all real workers. Each run uses four equal course cohorts followed by overlapping requests and a repeat waitlist request. The checks compare request IDs and fields at each stage, allocations against capacity, course waitlist positions, and the allocator's reported totals. The shutdown check forces output backpressure and verifies clean exit on input loss, output loss and SIGINT.

## Registration Surge

Open **Registration Surge**, choose 1–1,000 requests, and select **Start surge**. The panel creates distinct synthetic student IDs and cycles through the four courses. Requests enter the usual Student Portal queue and appear in its history. **Stop generation** stops future submissions. Requests already in flight stay in the pipeline.

The panel shows each worker PID, the shared process group ID, and the number of submitted, resolved, and interrupted requests. **Pause** and **Resume** control all three verified members of the group. Closing the window or pressing Ctrl+C stops generation, resumes the workers, and drains submitted requests before cleanup. A worker exit interrupts outstanding work and disables further submissions for the session.

The dashboard samples resolved requests per second and the number of in-flight requests. To fill **With vs without pause**, complete a run, then repeat the same request count and use **Pause** and **Resume** during one of the runs. The comparison uses elapsed wall time, including any pause, and shows completed requests per second for each run.

The live metric signals are `SeatTab::allocationProgress(processed, pending)` and `ClashTab::validationProgress(checked, pendingValidation, pendingDelivery)`. The processed and checked counters are cumulative within the worker session. The pending values are queue sizes sampled by each worker.

Run the Phase 7A regressions with `(cd build && ctest --output-on-failure -R 'registration_surge|worker_group_ctrl_c')`.

Select **Live metrics** in **Seat Allocator** or **Registration Surge** to see shared live session counters and 30-second throughput and queue graphs. Registration Surge also reports elapsed and active time for the current wave. See the [Phase 7B measurements](ALLOCATION_METRICS.md) for metric definitions, the six paired runs, and reproduction commands.

Select **Live metrics** in **Timetable Checker** or **Registration Surge** to see validation metrics and 30-second backlog and throughput graphs. See the [Phase 7C measurements](VALIDATION_METRICS.md) for the paired workloads and recovery timings.

The [Phase 7D integration and performance report](SURGE_INTEGRATION.md) documents the shared design and compares registration throughput with and without worker pauses across three trials.

The [Phase 8 QA report](FINAL_QA.md) records the application, repository, and xv6 acceptance checks.

The [Phase 9 final report](docs/final-report/README.md) includes the submission PDF, editable report, and supporting evidence.

## Directory layout

| Path | Responsibility |
|---|---|
| `app/` | Qt sidebar and module screens, shared dashboard theme, worker supervision, and performance charts |
| `common/ipc/` | Qt-independent IPC types, serialization, and [protocol](common/ipc/README.md) |
| `modules/student_portal/` | Student registration queue, scheduler, worker process, and Qt control frames |
| `modules/seat_allocator/` | Seat allocation and waiting list worker with Priority and Round Robin |
| `modules/timetable_clash_checker/` | Timetable validation worker with FIFO/LRU caching |
| `tests/` | Shared infrastructure tests |
| [`xv6/`](xv6/README.md) | Phase 6A baseline, QEMU setup, and scheduler patch plan |
