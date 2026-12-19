# Phase 8 final quality assurance

Muhammad Bilal Nasir (242755) · GitHub `BilalNasir10`

Synchronized base `3090e1f8c972a7efa633388b4d46f6cefda53d6d` on `origin/main`. The QA changes are on `feature/final-qa`. The base includes all completed development phases and the Phase 7D integration. [Phase 7D merge](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/12)

**Readiness.** Technical acceptance passed on the QA branch. Formal module sign-off depends on the instructor’s M1–M7 rubric. Submission packaging and the academic report remain separate deliverables.

## Acceptance checklist

| Gate | Status | Evidence |
| --- | --- | --- |
| 1 · Clean build | Verified | Built the complete application from a fresh checkout. Retested the QA changes in a separate fresh source tree and Release build. |
| 2 · All 36 automated tests | Verified | All 36 enumerated CTest cases passed in the QA-fixed Release build. |
| 3 · Application launch and GUI | Verified | Exercised the production binary in an isolated X11 desktop with Qt’s xcb backend. |
| 4 · Official M1–M7 for each module | **Pending rubric** | Audited the implementation evidence below. The numbered criteria and submission checklist were unavailable in the sources searched. |
| 5 · xv6 system calls, patches, and user tests | Verified | All four patches applied independently and built from the pinned MIT xv6 revision. Checked syscall numbers, dispatch entries, user stubs and test binaries. |
| 6 · QEMU and prior full `usertests` | Verified | Booted the combined patch on one and two CPUs. Ran three syscall tests and `forktest` on each. Matched the combined patch and upstream baseline to the prior full test record. |
| 7 · Shared extra feature and experiment evidence | Verified | Exercised coordinated controls, live measurements and recovery. Reconciled the recorded samples and regenerated the published comparison graph. |
| 8 · Failure handling and responsiveness | Verified | Covered invalid and repeat registrations, timetable clashes, worker exit, stale metrics, pause, and shutdown under outstanding work. |
| 9 · Repository inventory and credential audit | Verified | Checked tracked paths and historical objects. Gitleaks detected zero leaks in the scans. |
| 10 · Ubuntu 20.04 instructions | Verified after documentation fix | Added the install commands and explicit Python 3 dependency. Used the documented configure, build, test, launch, and offscreen smoke commands. |
| 11 · QA report | Delivered | This checklist records evidence, test results, limitations and remaining deliverables. |
| 12 · Defect fixes | Verified by the rerun | Clarified the Student Portal’s repeat-safe outcome messages and handled the allocator’s result notification read and poll failures. |

## Individual module evidence

The official wording for **M1, M2, M3, M4, M5, M6, and M7** remains unverified for all three modules. The rows below group observed behavior for comparison with the instructor’s rubric.

| Requirement area | Student Portal · Muhammad Ahmed Rathore | Seat Allocator · Muhammad Ayan Ali | Timetable Clash Checker · Muhammad Bilal Nasir |
| --- | --- | --- | --- |
| Processes | Qt starts a separate portal worker with `fork`/`execv`, displays its PID, and reaps it on exit. | Separate allocator PID in the verified worker group. Worker exit disables dependent registration. | Separate checker PID in the verified group. Checker termination disables submissions and interrupts outstanding work. |
| Unnamed IPC | Two nonblocking pipes carry Qt submissions, scheduling controls, stats and outcomes. The fixture checks partial and malformed frames. | Controls and stats use the GUI pipes. Integration tests exercise input and output pipe loss. | Cache controls, activity, conflicts and validation results use the GUI pipes. Input loss and malformed frames are covered. |
| Named IPC | Sends requests through `portal_to_clash` and matches results from `seat_to_portal` by request, student and course. | Reads `clash_to_seat` and sends matched outcomes over `seat_to_portal`. Tests cover peer loss and reconnection. | Reads `portal_to_clash`, sends validated decisions through `clash_to_seat`, and settles reservations from matched allocation feedback. |
| Signals and cleanup | `SIGUSR1` requests a status snapshot. `SIGINT` stops the worker and the Qt parent drains active submissions during normal shutdown. | `SIGUSR2` requests a snapshot. `SIGINT` wakes waiting work and joins the worker threads. | `SIGALRM` requests or triggers reporting. `SIGINT` releases the pending-work wait and joins the threads. |
| Threads and synchronization | Receiver and scheduler use a mutex and semaphore. The scheduler has a 1 MiB stack. | Receiver and allocator use a mutex, semaphore and result wakeup. The allocator has a 1 MiB stack. | Receiver and validator use a mutex and semaphore. The validator has a 1 MiB stack. |
| Algorithms and domain rules | FCFS and SJF select ready requests. The tests check scheduling order, request validation and measured waiting/service times. | Priority scheduling and 4 ms Round Robin allocate within course capacity. Duplicates retain the original seat decision or waitlist position. Conflicts are skipped. | FIFO and LRU cache policies are measurable. Reservation and overlap checks prevent concurrent conflicting allocations and release waitlisted reservations. |
| Qt and performance evidence | Request history, worker status, wait/turnaround statistics and a same-workload FCFS/SJF comparison graph. | Request/capacity/waitlist views, Priority/Round Robin comparison and live queue/throughput charts shared with Surge. | Timetable and validation history, FIFO/LRU hit-rate comparison, and live queue/throughput charts with pause, stale and recovery status. |

Implementation and test sources are tracked in [Qt worker supervision](app/portal_process.cpp), [Student Portal](modules/student_portal/worker.cpp), [Seat Allocator](modules/seat_allocator/worker.cpp), [Timetable Clash Checker](modules/timetable_clash_checker/worker.cpp), [IPC protocol](common/ipc/README.md) and [CTest configuration](CMakeLists.txt).

## Automated test results

The final CTest logs were reconciled against the 36 case names from `ctest -N` in the QA-fixed Release build. All cases passed across batches.

| Test family | Passed | Coverage |
| --- | ---: | --- |
| IPC and Qt launch | 2/2 | Frame handling and production-window smoke test. |
| Student Portal | 4/4 | Scheduler, worker reaping, widget and portal integration. |
| Seat Allocator | 2/2 | Worker integration and widget, including waitlist positions and repeat requests. |
| Timetable Clash Checker | 3/3 | Timetable rules, FIFO integration and desktop pipeline fixture. |
| System pipeline and worker shutdown | 4/4 | 100, 500 and 1,000-request pipeline runs and forced output backpressure. |
| Surge generation, controls and integration | 7/7 | Three workload sizes, close, worker failure, Ctrl+C with paused workers, and joint allocation and validation recovery. |
| Allocation metrics | 6/6 | Baseline and paused runs at 100, 500 and 1,000 requests. |
| Validation metrics | 8/8 | Baseline and paused runs at all three sizes, stale metrics and checker failure. |

## Desktop and failure checks

The production Qt window displayed all four tabs. The portal accepted a valid student ID, rejected zero, processed a repeat request without consuming another seat, and showed a rejection for courses 101 and 102 for the same student. The SJF control and FCFS/SJF comparison were exercised. The allocator displayed both policy curves, accepted Round Robin, retained the prior seat outcome for the repeat, and displayed per-course waitlist positions. The checker displayed its conflict, cache comparison, LRU selection, live rates, and backlog.

In the desktop surge, the tester switched tabs while all three workers were in the Linux stopped state. Both worker rates showed zero. The application resumed those workers and resolved all 100 generated requests with zero in flight. The panel reported 4.78 s elapsed, 3.91 s active and 124.0 ms validation recovery. The pool held 44 seats and 57 waitlist entries across the session, which also included the three earlier manual requests. A second group pause and surge preceded a `SIGINT` to the Qt parent. The production application exited with status 0, reaped its three children and removed the FIFO directory. The automated cases also check paused close, group-leader and checker failure, stale validation reports, unrelated process isolation, malformed IPC, FIFO backpressure, and interrupted-request accounting.

The initial build exposed an unchecked result-notification read in the Seat Allocator. The fix retries an interrupted wakeup read, accepts a drained nonblocking event and stops on a hard channel error. The initial desktop run also exposed a portal log message that described an already-held seat as a new allocation. Portal event wording now confirms seat or waitlist status, and the allocator continues to distinguish first and repeat requests.

## xv6 acceptance

The fresh builds started from MIT xv6-public `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. Each variant passed strict patch application and built `xv6.img` and `fs.img`. Checked the syscall macro, kernel table, user declaration, assembly stub, test source and built user executable for each applicable syscall.

| Patch | CPUs | Fresh QEMU results |
| --- | ---: | --- |
| Priority | 1 | `setpriority` (22), `prioritytest` and `forktest` passed. |
| Quantum | 1 | `setquantum` (23), `quantumtest` and `forktest` passed. |
| CPU limit | 1 | `setcpulimit` (24), `cpulimittest` and `forktest` passed. |
| Combined | 1 | `prioritytest`, `quantumtest`, `cpulimittest`, and `forktest` passed. |
| Combined | 2 | `prioritytest smp`, `quantumtest smp`, `cpulimittest`, and `forktest` passed. |

The combined patch has Git blob ID `48e85fabba992616259580be44f298cd081a2c28` at the audited base, at the kernel revision verified in Phase 6E, and at the Phase 6E report commit. Phase 6E records `ALL TESTS PASSED` for full upstream `usertests` on one and two CPUs at the same pinned upstream revision. Phase 8 relies on that recorded full-suite result and the fresh guest smoke runs above. [Phase 6E evidence](xv6/INTEGRATION.md)

## Shared feature and repository audit

- The surge panel generates up to 1,000 distinct requests on the regular registration pipeline. The verified group controls maintain GUI responsiveness. The two workers publish live throughput, pending and queued work, peak depths, and outcomes. The checker marks stale metrics and records recovery after the group continues.
- Phase 7C contains 1,826 timeline samples across six runs. All six ended with zero pending validations and worker backlog, and recorded paused throughput was zero. Phase 7D contains 18 measurements across three paired trials at each workload size and 27 pause checkpoints. Recomputed means, ranges, conservation totals, and recovery measurements agree with the report. Gnuplot 5.2.8 regenerated the checked-in comparison PNG byte for byte from the tracked CSV. [Allocation results](ALLOCATION_METRICS.md) · [Validation results](VALIDATION_METRICS.md) · [Integration results and raw data](SURGE_INTEGRATION.md)
- The synchronized checkout contained all 75 tracked paths. The audit checked those paths and 163 unique reachable historical blobs for excluded file types. Gitleaks 8.30.1 found zero matches in the base, the historical blobs, and the QA candidate. The measured charts are the tracked PNGs. Compiler outputs, kernel images, credential paths, private configuration, and packaging files were absent from the audited tracked source. Git’s ignore rules cover local application builds and xv6 worktrees.
- Ubuntu 20.04.6 LTS, GCC 9.4.0, CMake 3.16.3, Qt 5.12.8, Python 3.8, and QEMU 4.2.1 were used. The release app resolved all linked libraries on the host. [Build and run](README.md#build-and-run)

## Known limitations and remaining deliverables

- The course catalog and schedules are fixed examples, service times are simulated, and registrations and waitlists live in memory for one application session. Following a worker failure, a new application session is needed for further registrations.
- Fixed-priority xv6 scheduling permits starvation of lower-priority runnable jobs. CPU budget measurements have timer-tick resolution, and guest smoke checks cover specific interleavings. [Kernel limitations](xv6/INTEGRATION.md#scheduling-observations-and-limitations)
- Obtain the instructor’s M1–M7 wording and submission checklist to complete formal module and submission sign-off.
- Prepare the final submission ZIP and academic report in the submission phase.
