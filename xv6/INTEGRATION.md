# Phase 6E kernel integration verification

Muhammad Bilal Nasir (242755) verified B18 main at `3a43911` on Ubuntu as `bilal`. The merge history contains Ahmed's priority contribution (`dd68cef`), Ayan's quantum contribution (`9260218`) and Bilal's CPU-limit contribution (`04475b5`).

## Patch and guest verification

Every row used a separate clean checkout of MIT xv6-public commit `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. Each patch applied with `git apply --whitespace=error-all`. GNU Make built both disk images directly from the patched source. Follow the linked guides for the build and QEMU commands.

| Patch | Syscalls | Guest tests |
| --- | --- | --- |
| [Individual priority](patches/22-setpriority.patch) | 22 | [prioritytest](PRIORITY.md) passed on one CPU |
| [Individual quantum](patches/23-setquantum.patch) | 23 | [quantumtest](QUANTUM.md) passed on one CPU |
| [Individual CPU limit](patches/24-setcpulimit.patch) | 24 | [cpulimittest](CPULIMIT.md) passed on one CPU |
| [Combined](patches/24-setcpulimit-combined.patch) | 22–24 | All three test sources and guest executables present |

For combined verification, follow the [combined build instructions](CPULIMIT.md) using the combined patch alone. Boot a fresh QEMU snapshot for each CPU count. At the shell run prioritytest, quantumtest, cpulimittest, forktest and usertests in that order. Pass the argument `smp` to the first two commands on two CPUs.

## Scheduling observations and limitations

On one CPU, the priority-5 worker completed 703 batches while its priority-4 peer completed zero during the 16-tick observation. Two priority-7 peers both progressed. Strict priority can starve lower-priority workers indefinitely while higher-priority runnable work occupies every CPU. A higher-priority wakeup takes effect at the next dispatch.

On the same boot the quantum observer waited 100 wall ticks for a configured 100-tick slice. With priority 10, quantum 100 and a 12-CPU-tick budget, the busy child was reaped after 14 wall ticks. Adding a 25-tick sleep gave 39 wall ticks. CPU usage is sampled on each local timer interrupt. The process-table lock protects the budget and slice decision, and the handler marks an exhausted process killed before considering slice expiry. Kernel work may continue until a safe exit point. Wall-clock timings include dispatch and cleanup and can vary across CPUs.

QEMU exercises particular interleavings. Passing SMP tests can detect observable hangs, termination errors and scheduling conflicts but cannot prove race freedom.

## Final results

Both combined boots passed prioritytest, quantumtest, cpulimittest, standalone forktest and the full upstream usertests suite. Both printed `fork test OK` and `ALL TESTS PASSED` and returned to the shell. On two CPUs the observer ran immediately during the 100-tick slice. The busy and sleeping budget workers were reaped after 12 and 38 wall ticks respectively. No panic, deadlock, unexpected termination or scheduling conflict was observed.

The [Linux application build and test commands](../README.md) passed all 15 CTest cases in 68.19 seconds using the Qt offscreen platform, including the 1000-registration pipeline and worker shutdown tests.
