# Pull request 16 integration verification

The integration combines the redesigned registration dashboard and cancellation protocol at `40ba23fc1ab6c5d64b28675c574b86ef97be838e` with main at `7d87d1cb3a488e3faacbdd9ae7962aebb76f0287`.

The existing pull request is [PR 16](https://github.com/242749-dev/B18-UniversityCourseRegistrationPortal/pull/16), from `feature/registration-surge` into `main`. The clean source branch was backed up locally as `backup/pr16-before-main-40ba23f`. GitHub account `242749-dev` and Git identity Muhammad Ahmed Rathore, `242749@students.au.edu.pk`, were verified before integration.

## Conflict decisions

| File | Resolution |
| --- | --- |
| `CMakeLists.txt` | Build the dashboard resources and styling together with main's allocation and validation metrics. Retain automatic resource compilation and every test registration. |
| `app/clash_tab.cpp` | Preserve the redesigned tables, cache comparison and promotion history. Add main's live validation graph, pending-request tracking and metrics publishing. Give the live graph its own panel to avoid clipping inside the bounded timetable row. |
| `app/registration_surge.cpp` | Preserve throughput, backlog and pause-comparison charts. Use main's constructor with all three module references, connect both live metric views, and retain elapsed and active timing. |
| `app/registration_surge.h` | Retain both pause-comparison state and main's timing interface and chronological state. |
| `app/registration_window.cpp` | Preserve sidebar navigation, cancellation callbacks, waitlist updates and ordered timetable feedback. Connect main's validation submission and interruption tracking, and pass module references to Surge. |
| `app/seat_tab.cpp` | Preserve capacity cards, cancellation outcomes, promotion updates and waitlist positions. Connect main's allocation metrics view alongside the policy benchmark. |
| `common/ipc/README.md` | Document the cancellation and promotion handshake together with M3 `sigaction()` refresh handlers and graceful `signalfd` shutdown. |
| `modules/seat_allocator/worker.cpp` | Keep cancellation and promotion state transitions, ordered snapshots and held vacancies. Include main's queue snapshots, cumulative unique allocation outcomes and waiting-time totals. Duplicate requests retain their original outcome without incrementing unique outcome totals. |
| `modules/timetable_clash_checker/worker.cpp` | Retain releases and provisional promotion reservations. Timestamp promotion jobs using main's queue representation and count every actual validation check in live metrics. |
| `tests/registration_surge_test.cpp` | Keep main's timed drain of already-written outcomes before pause assertions. Drive redesigned sidebar navigation for the integration experiment and retain seven request-table columns. |

The unconflicted `app/clash_tab.h` also required distinct names for metric labels and the validation sample. The Student Portal's custom signal handler merged with its expanded cancellation feedback protocol.

## Preservation checks

The final academic PDF, editable ODT, evidence and report guide remain byte-for-byte identical to main. They describe the historical revision identified in their guide. The original scheduling implementations and all xv6 files also remain identical to main.

The four xv6 patches were each applied with `git apply --check --whitespace=error-all` and `git apply --whitespace=error-all` to a fresh export of pinned MIT xv6-public revision `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. Each fresh tree built `xv6.img` and `fs.img` successfully.

## Validation

The application was configured in a fresh `build-integration` directory with CMake, C++17, Debug assertions, and `BUILD_TESTING=ON`. The full 41-case CTest suite was run with `ctest --output-on-failure -j2`. All 41 scenarios passed with zero failures in 351.45 seconds. The suite covers IPC, all module widgets and schedulers, 100/500/1000-request pipelines, worker shutdown, all three refresh signals, cancellation, promotion, paused and baseline allocation and validation metrics, stale samples, failure recovery, joint surge integration and process-group interrupts.

The production executable launched on the X11 desktop and passed its four-module navigation smoke check. A desktop harness using the production `RegistrationWindow` exercised capacity exhaustion, duplicate registrations, leaving the middle of a waitlist, two cancellations, promotion around a conflicting head candidate, timetable release, later eligibility of that candidate, cancellation with an empty queue, and re-registration. It captured all four modules. Screenshot review found a clipped validation graph in the initial combined layout. Moving that graph to its own panel resolved the clipping, and the final desktop scenario passed again with visible graph traces.

Every standalone xv6 patch passed its syscall test and `forktest` in a fresh one-CPU QEMU snapshot. The combined patch passed `prioritytest`, `quantumtest`, `cpulimittest`, `forktest`, and the full upstream `usertests` on both one and two CPUs. Both full suites printed `ALL TESTS PASSED`.

An initial application run reached 32 passing scenarios before its command session ended with SIGTERM, status 143. The concurrent kernel verification session also ended with status 143. Neither log reported a test assertion failure. Both validation jobs were restarted, preserving the earlier logs. The completed reruns are the acceptance results.

A scan of tracked paths and file contents found no ELF executables, object files, static or shared libraries, kernel images, credential paths, private-key headers, AWS access-key patterns, or GitHub-token patterns. Build outputs, GUI captures, and QEMU trees remained in ignored build directories or `/tmp`. This was a path, magic-byte and credential-pattern scan, without Gitleaks installed.

## Limitations

Registrations and waitlists remain in memory for the current session, course data and service times remain fixed demonstrations, and worker failure requires a new session for further registration. xv6 strict priority can starve lower priorities. Automated and QEMU tests exercise specific interleavings and cannot establish race freedom.
