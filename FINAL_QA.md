# Phase 8 final quality assurance

Muhammad Bilal Nasir (242755) · GitHub `BilalNasir10`

Synchronized base `3090e1f8c972a7efa633388b4d46f6cefda53d6d` on `origin/main`. The QA changes are on `feature/final-qa`. The base includes all completed development phases and the Phase 7D integration. [Phase 7D merge](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/12)

The M3 correction starts from `171400ddb6254247e7d416fe07b21516183fa220`, the merge of the Phase 8 QA branch into `main`. [Phase 8 merge](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/13)

**Readiness.** The repository audit verifies M1–M7 for all three modules. The final submission PDF and source package are pending.

## Acceptance checklist

| Gate | Status | Evidence |
| --- | --- | --- |
| 1 · Clean build | Verified | Built the complete application from a fresh checkout. Retested the QA changes in a separate fresh source tree and Release build. |
| 2 · Original suite and new refresh tests | Verified | All 36 existing CTest cases and the three new refresh cases passed in the M3-corrected Release build. |
| 3 · Application launch and GUI | Verified | Exercised the production binary in an isolated X11 desktop with Qt’s xcb backend. |
| 4 · Official M1–M7 for each module | **Verified** | Each module registers its own refresh handler with `sigaction()` and preserves graceful `SIGINT` shutdown. The module checklist and focused test evidence appear below. |
| 5 · xv6 system calls, patches, and user tests | Verified | All four patches applied independently and built from the pinned MIT xv6 revision. Checked syscall numbers, dispatch entries, user stubs and test binaries. |
| 6 · QEMU and prior full `usertests` | Verified | Booted the combined patch on one and two CPUs. Ran three syscall tests and `forktest` on each. Matched the combined patch and upstream baseline to the prior full test record. |
| 7 · Shared extra feature and experiment evidence | Verified | Exercised coordinated controls, live measurements and recovery. Reconciled the recorded samples and regenerated the published comparison graph. |
| 8 · Failure handling and responsiveness | Verified | Covered invalid and repeat registrations, timetable clashes, worker exit, stale metrics, pause, and shutdown under outstanding work. |
| 9 · Repository inventory and credential audit | Verified | Checked tracked paths and historical objects. Gitleaks detected zero leaks in the scans. |
| 10 · Ubuntu 20.04 instructions | Verified after documentation fix | Added the install commands and explicit Python 3 dependency. Used the documented configure, build, test, launch, and offscreen smoke commands. |
| 11 · QA report | Delivered | This checklist records evidence, test results, limitations and remaining deliverables. |
| 12 · Defect fixes | Verified by the rerun | Clarified the Student Portal’s repeat-safe outcome messages and handled the allocator’s result notification read and poll failures. |

## Official CS-325L individual module checklist

| Requirement | Student Portal · Muhammad Ahmed Rathore | Seat Allocator · Muhammad Ayan Ali | Timetable Clash Checker · Muhammad Bilal Nasir |
| --- | --- | --- | --- |
| **M1** · Child process using `fork` and `exec`, with `wait` or `waitpid` | **Verified.** `PortalProcess` uses the common supervisor to `fork` and `execv` the portal worker and reap it with `waitpid`. The reaping test checks process cleanup. [Portal process test](tests/portal_process_test.cpp) | **Verified.** The Seat tab starts `b18_seat_worker` through the same `fork`/`execv`/`waitpid` paths. The paused-close test checks child cleanup. [Seat tab](app/seat_tab.cpp) · [Surge test](tests/registration_surge_test.cpp) | **Verified.** The Clash tab starts `b18_clash_worker` through the same `fork`/`execv`/`waitpid` paths. Worker failure and child cleanup are covered. [Clash tab](app/clash_tab.cpp) · [Surge test](tests/registration_surge_test.cpp) |
| **M2** · Unnamed pipe and named FIFO carrying actual data | **Verified.** The unnamed pipes carry submissions, scheduler commands and outcomes. `portal_to_clash` carries real requests and `seat_to_portal` carries matched allocation decisions. [Portal integration](tests/portal_integration_test.py) | **Verified.** The unnamed pipes carry policy controls, stats and seat outcomes. Validation decisions arrive on `clash_to_seat`. Seat decisions leave on `seat_to_portal`. [Seat integration](tests/seat_integration_test.py) | **Verified.** The unnamed pipes carry policy commands, settlement feedback, conflicts and validation results. Requests arrive on `portal_to_clash` and validation decisions leave on `clash_to_seat`. [Clash integration](tests/clash_integration_test.py) |
| **M3** · Custom signal handler and graceful `SIGINT` shutdown | **Verified.** The portal registers `requestStats` for `SIGUSR1`. The worker loop reports current scheduler statistics and joins both threads on shutdown. [Portal worker](modules/student_portal/worker.cpp) | **Verified.** The allocator registers `requestStats` for `SIGUSR2`. The worker loop publishes the allocation snapshot and wakes and joins both threads on shutdown. [Allocator worker](modules/seat_allocator/worker.cpp) | **Verified.** The checker registers `requestCacheStats` for `SIGALRM`. Normal worker execution requests a cache report and rearms the periodic alarm. Shutdown releases the semaphore wait and joins both threads. [Checker worker](modules/timetable_clash_checker/worker.cpp) |
| **M4** · At least two concurrent threads, one with a non-default thread attribute | **Verified.** Receiver and scheduler run concurrently. `pthread_attr_setstacksize` sets the scheduler stack to 1 MiB. [Portal worker](modules/student_portal/worker.cpp) | **Verified.** Receiver and allocator run concurrently. `pthread_attr_setstacksize` sets their stack size to 1 MiB. [Allocator worker](modules/seat_allocator/worker.cpp) | **Verified.** Receiver and validator run concurrently. `pthread_attr_setstacksize` sets the validator stack to 1 MiB. [Checker worker](modules/timetable_clash_checker/worker.cpp) |
| **M5** · Semaphore and mutex on shared data | **Verified.** The semaphore wakes the scheduler for queued requests. The mutex guards the ready queue and shared worker state. [Portal worker](modules/student_portal/worker.cpp) | **Verified.** The semaphore wakes the allocator for queued jobs. The mutex guards the queue and seat and waitlist state. [Allocator worker](modules/seat_allocator/worker.cpp) | **Verified.** The receiver posts the semaphore for queued validations. The mutex guards the queue, timetable reservations and cache access. [Checker worker](modules/timetable_clash_checker/worker.cpp) |
| **M6** · Two assigned algorithms and a performance graph | **Verified.** The widget graphs mean wait, turnaround and throughput for FCFS and SJF on the same 12-job workload. [Portal widget test](tests/portal_widget_test.cpp) | **Verified.** The widget graphs the same metrics for Priority and 4 ms Round Robin on the same 12-job workload. [Seat widget test](tests/seat_widget_test.cpp) | **Verified.** The graph compares FIFO and LRU cache hit rates on the same 24 lookups at capacities one through six. [Clash widget test](tests/clash_widget_test.cpp) |
| **M7** · Responsive individual Qt panel | **Verified.** The desktop panel accepted input, switched policy and updated request history, worker status and the scheduler graph. | **Verified.** The desktop panel switched policies and updated capacity, seat outcomes, waitlists and charts. | **Verified.** The desktop panel switched cache policy, displayed validation history and live metrics, and remained accessible during the group pause. |

The [Qt process supervisor](app/portal_process.cpp) uses nonblocking pipes and `QSocketNotifier` to keep the UI processing input while children do work. The [system integration test](tests/system_integration_test.py) exercised real FIFO traffic among the three workers. The [worker shutdown test](tests/worker_shutdown_test.py) observed the main thread and two worker threads for each executable, then verified exit status 0 and reaping in the `SIGINT` case.

### M3 signal tests

Each custom handler only sets a `volatile sig_atomic_t` flag. The workers block the refresh signal before creating their background threads. The main worker thread unmasks it atomically while waiting in `ppoll()`, then handles the refresh in normal execution with the signal masked again. `SIGINT` stays blocked and continues through `signalfd` for graceful shutdown. [Worker signal setup](common/worker_signals.h) · [Ubuntu ppoll manual](https://manpages.ubuntu.com/manpages/focal/man2/poll.2.html)

| Focused CTest case | Observed result |
| --- | --- |
| `portal_signal_refresh` | `SIGUSR1` produced a fresh scheduler snapshot with one serviced request and an empty ready queue. |
| `seat_signal_refresh` | `SIGUSR2` produced a fresh allocation snapshot with one processed request, one occupied seat, and zero waitlisted requests. |
| `clash_signal_refresh` | `SIGALRM` produced fresh cache statistics with one hit, one miss, and one fault. The test synchronized with the checker’s periodic alarm to distinguish the requested snapshot. |

All three tests verified a caught refresh signal and the two background threads’ masks via `/proc`. Each tested refresh while running, confirmed a refresh stayed pending while the worker was stopped, verified a fresh report after `SIGCONT`, and checked exit status 0 after `SIGINT`. [Focused test source](tests/worker_signal_test.py)

## Automated test results

The M3-corrected Release build passed all 39 CTest cases across batches. The case names were reconciled against the original 36-case inventory and the three new focused refresh tests.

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
| Custom refresh handlers | 3/3 | `SIGUSR1`, `SIGUSR2`, and `SIGALRM` refresh, pending signals through pause/resume, and graceful `SIGINT` exit. |

## Desktop and failure checks

The production Qt window displayed all four tabs. The portal accepted a valid student ID, rejected zero, processed a repeat request without consuming another seat, and showed a rejection for courses 101 and 102 for the same student. The SJF control and FCFS/SJF comparison were exercised. The allocator displayed both policy curves, accepted Round Robin, retained the prior seat outcome for the repeat, and displayed per-course waitlist positions. The checker displayed its conflict, cache comparison, LRU selection, live rates, and backlog.

In the desktop surge, the tester switched tabs while all three workers were in the Linux stopped state. Both worker rates showed zero. The application resumed those workers and resolved all 100 generated requests with zero in flight. The panel reported 4.78 s elapsed, 3.91 s active and 124.0 ms validation recovery. The pool held 44 seats and 57 waitlist entries across the session, which also included the three earlier manual requests. A second group pause and surge preceded a `SIGINT` to the Qt parent. The production application exited with status 0, reaped its three children and removed the FIFO directory. The automated cases also check paused close, group-leader and checker failure, stale validation reports, unrelated process isolation, malformed IPC, FIFO backpressure, and interrupted-request accounting.

The initial build exposed an unchecked result-notification read in the Seat Allocator. The fix retries an interrupted wakeup read, accepts a drained nonblocking event and stops on a hard channel error. The initial desktop run also exposed a portal log message that described an already-held seat as a new allocation. Portal event wording now confirms seat or waitlist status, and the allocator continues to distinguish first and repeat requests.

## xv6 acceptance

The fresh builds started from MIT xv6-public `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. Each variant passed strict patch application and built `xv6.img` and `fs.img`. Checked the syscall macro, kernel table, user declaration, assembly stub, test source and built user executable for each applicable syscall.

### Per-member xv6 requirements

| Member | New syscall | Corresponding kernel behavior | User test program | Individual Git diff patch |
| --- | --- | --- | --- | --- |
| Muhammad Ahmed Rathore (242749) | **Verified.** `setpriority(int priority)`, syscall 22. | **Verified.** The scheduler selects the highest runnable priority and rotates among runnable processes at that priority. [Priority design](xv6/PRIORITY.md) | **Verified.** `prioritytest.c` builds as `prioritytest` and passed in the individual guest. | **Verified.** The individual diff applied to the pinned upstream tree. [22-setpriority.patch](xv6/patches/22-setpriority.patch) |
| Muhammad Ayan Ali (242746) | **Verified.** `setquantum(int ticks)`, syscall 23. | **Verified.** The scheduler loads a per-process slice at dispatch and the local timer preempts at slice expiry. [Quantum design](xv6/QUANTUM.md) | **Verified.** `quantumtest.c` builds as `quantumtest` and passed in the individual guest. | **Verified.** The individual diff applied to the pinned upstream tree. [23-setquantum.patch](xv6/patches/23-setquantum.patch) |
| Muhammad Bilal Nasir (242755) | **Verified.** `setcpulimit(int ticks)`, syscall 24. | **Verified.** The timer charges running CPU ticks to each process and marks it killed at budget exhaustion. The normal trap and syscall paths handle exit. [CPU limit design](xv6/CPULIMIT.md) | **Verified.** `cpulimittest.c` builds as `cpulimittest` and passed in the individual guest. | **Verified.** The individual diff applied to the pinned upstream tree. [24-setcpulimit.patch](xv6/patches/24-setcpulimit.patch) |

### Observed QEMU results

| Patch | CPUs | Fresh QEMU results |
| --- | ---: | --- |
| Priority | 1 | `setpriority` (22), `prioritytest` and `forktest` passed. |
| Quantum | 1 | `setquantum` (23), `quantumtest` and `forktest` passed. |
| CPU limit | 1 | `setcpulimit` (24), `cpulimittest` and `forktest` passed. |
| Combined | 1 | `prioritytest`, `quantumtest`, `cpulimittest`, and `forktest` passed. |
| Combined | 2 | `prioritytest smp`, `quantumtest smp`, `cpulimittest`, and `forktest` passed. |

The combined patch has Git blob ID `48e85fabba992616259580be44f298cd081a2c28` at the audited base, at the kernel revision verified in Phase 6E, and at the Phase 6E report commit. The earlier full upstream `usertests` runs are documented in Phase 6E. The fresh Phase 8 observations are the syscall and fork tests above. [Phase 6E evidence](xv6/INTEGRATION.md)

## Official CS-325L group checklist

| Requirement | Status | Evidence |
| --- | --- | --- |
| One integrated Qt application with three modules | **Verified** | `b18_portal` hosts the Student Portal, Seat Allocator, and Timetable Clash Checker. Desktop checks and the 100-, 500-, and 1,000-request pipeline cases verified the integration. [Qt window](app/registration_window.cpp) · [System integration](tests/system_integration_test.py) |
| Combined xv6 patch that compiles and boots | **Verified** | The combined diff built both disk images and booted fresh one- and two-CPU QEMU guests. The guest results are listed above. [Combined Git diff](xv6/patches/24-setcpulimit-combined.patch) |
| Shared extra feature with a new OS mechanism, GUI controls, and measured experiment graph | **Verified** | Registration Surge adds coordinated Linux worker process-group control using verified child membership and `SIGSTOP`/`SIGCONT`. The Qt controls generated, paused and resumed workloads. The Phase 7D comparison graph was regenerated byte for byte from the 18 recorded trials. [Worker-group code](app/worker_group.cpp) · [Experiment report](SURGE_INTEGRATION.md) · [Comparison graph](docs/surge-integration/throughput.png) |
| README and reproducible build instructions | **Verified** | A clean Ubuntu 20.04 Release build used the documented dependencies and CMake steps. The README also gives desktop and offscreen launch commands and points to the pinned xv6 instructions. [Build and run](README.md#build-and-run) · [xv6 build](xv6/README.md#checkout-build-and-boot) |
| Final PDF report | **Pending** | This Markdown document is the Phase 8 QA record. The final PDF is a separate submission deliverable. |
| Submission source code | **Source verified · package pending** | The tracked application, tests and xv6 patches built from clean source. The final source bundle remains a submission deliverable. [Source layout](README.md#directory-layout) |

## Shared feature and repository audit

- The surge panel generates up to 1,000 distinct requests on the regular registration pipeline. The verified group controls maintain GUI responsiveness. The two workers publish live throughput, pending and queued work, peak depths, and outcomes. The checker marks stale metrics and records recovery after the group continues.
- Phase 7C contains 1,826 timeline samples across six runs. All six ended with zero pending validations and worker backlog, and recorded paused throughput was zero. Phase 7D contains 18 measurements across three paired trials at each workload size and 27 pause checkpoints. Recomputed means, ranges, conservation totals, and recovery measurements agree with the report. Gnuplot 5.2.8 regenerated the checked-in comparison PNG byte for byte from the tracked CSV. [Allocation results](ALLOCATION_METRICS.md) · [Validation results](VALIDATION_METRICS.md) · [Integration results and raw data](SURGE_INTEGRATION.md)
- The synchronized checkout contained all 75 tracked paths. The audit checked those paths and 163 unique reachable historical blobs for excluded file types. Gitleaks 8.30.1 found zero matches in the base, the historical blobs, and the QA candidate. The measured charts are the tracked PNGs. Compiler outputs, kernel images, credential paths, private configuration, and packaging files were absent from the audited tracked source. Git’s ignore rules cover local application builds and xv6 worktrees.
- Ubuntu 20.04.6 LTS, GCC 9.4.0, CMake 3.16.3, Qt 5.12.8, Python 3.8, and QEMU 4.2.1 were used. The release app resolved all linked libraries on the host. [Build and run](README.md#build-and-run)

## Known limitations and remaining deliverables

- The course catalog and schedules are fixed examples, service times are simulated, and registrations and waitlists live in memory for one application session. Following a worker failure, a new application session is needed for further registrations.
- Fixed-priority xv6 scheduling permits starvation of lower-priority runnable jobs. CPU budget measurements have timer-tick resolution, and guest smoke checks cover specific interleavings. [Kernel limitations](xv6/INTEGRATION.md#scheduling-observations-and-limitations)
- Prepare the final PDF report and source submission package in the submission phase.
