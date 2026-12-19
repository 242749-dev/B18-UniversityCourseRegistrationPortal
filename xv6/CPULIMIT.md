# Phase 6D · CPU execution limits

Muhammad Bilal Nasir (`BilalNasir10`) implemented syscall **24**, `int setcpulimit(int ticks)`, for MIT xv6-public x86 at `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`.

## Contract

The call returns 0 on success. A positive limit is an absolute count of local timer ticks since process allocation. Zero disables enforcement and is the default. Accounting continues while unlimited. An unreadable argument, a negative value, or a positive limit at or below the count already consumed returns -1 and preserves the setting. For example, after five CPU ticks, setting a limit of eight leaves three ticks. Changing the limit never clears the count or a pending kill.

- Allocation resets both fields, including on slot reuse. A forked child inherits the limit with zero ticks used. Its parent's consumption and subsequent configuration changes are independent.
- Exec replaces the program image in the same process and retains both fields.
- The user declaration and assembly stub invoke syscall 24. The dispatch table routes it to `sys_setcpulimit`, which fetches the integer with `argint`. The setter validates and installs it under `ptable.lock`.

Each local APIC timer interrupt calls `cputick` after the CPU 0 clock update (if applicable), release of the clock lock and APIC acknowledgement. Under `ptable.lock`, the current RUNNING process receives one sample, including interruptible kernel work on its behalf. Sleeping, blocked, runnable but undispatched processes and idle CPUs receive none. Sampling has tick resolution. The count saturates at INT_MAX, the largest possible finite limit.

On exhaustion the kernel sets `killed` and skips slice preemption. The existing trap and syscall checks exit safely before returning to user space. Kernel work can continue until a safe exit point. Otherwise the standalone kernel yields each tick. The combined kernel advances the slice and yields only on slice expiry. Both release the lock before yielding. Priority selection and slice initialization on dispatch remain unchanged.

## Reproduce

Use the [baseline tools and clone](README.md). Choose **one** patch per fresh checkout. The [individual patch](patches/24-setcpulimit.patch) contains only Phase 6D. The [combined patch](patches/24-setcpulimit-combined.patch) includes Ahmed's [priority](PRIORITY.md) and Ayan's [quantum](QUANTUM.md) changes, with shared registrations merged and the timer decision unified. Both start directly from MIT.

```sh
# From the B18 root, use variant=combined for the second build.
variant=individual
patch=24-setcpulimit.patch
if [ "$variant" = combined ]; then patch=24-setcpulimit-combined.patch; fi
base=eeb7b415dbcb12cc362d0783e41c3d1f44066b17
git -C xv6/upstream worktree add --detach "../worktrees/limit-$variant" "$base"
cd "xv6/worktrees/limit-$variant"
git apply --check --whitespace=error-all "../../patches/$patch"
git apply --whitespace=error-all "../../patches/$patch"
make -j4 TOOLPREFIX= xv6.img fs.img
TMPDIR=/tmp make TOOLPREFIX= QEMU=qemu-system-i386 CPUS=1 \
  QEMUEXTRA='-accel tcg -nic none -snapshot' qemu-nox
```

Run `cpulimittest`, then on combined builds run `prioritytest` and `quantumtest`. Finish with `forktest` and `usertests`. Exit with Ctrl+A then X. Repeat in a fresh snapshot with `CPUS=2`, adding the argument `smp` to the priority and quantum commands only.

## QEMU results

Ubuntu 20.04.6 LTS, GCC 9.4.0, QEMU 4.2.1, TCG, 512 MiB and snapshot disks. The test clears a four-tick limit, runs for ten wall ticks and verifies that a limit of two is then invalid. It also exercises both signed integer extremes. Each child sends a pipe marker after setup. The parent checks for EOF before the child can send a second marker after a 120-wall-tick loop, then reaps it. An invalid update just before each worker's final loop checks preservation of the finite cap.

The columns below show elapsed **wall ticks** measured by the parent across three runs per configuration. The fork worker inherits 50 ticks and runs six wall ticks before signalling. The parent then burns another 25 wall ticks and confirms that a 12-tick limit is rejected. Its next child successfully installs that limit, demonstrating a fresh count. The busy and sleep workers have a 12-tick cap. The sleep worker sleeps for 25 ticks. The exec worker has a 50-tick cap to allow for loading the image. It runs for six ticks before reloading itself and checks that a limit of two is still rejected. Combined workers select priority 10 and a 100-tick quantum, then sleep two ticks to activate the slice.

| Build | CPUs | Fork | Busy | Sleep | Exec | cpulimittest | prioritytest | quantumtest |
| --- | ---: | ---: | ---: | ---: | ---: | --- | --- | --- |
| Individual | 1 | 50–51 | 12 | 37 | 50–51 | 3/3 | — | — |
| Individual | 2 | 51–63 | 14–19 | 35–39 | 59–66 | 3/3 | — | — |
| Combined | 1 | 52–53 | 14–17 | 39 | 52 | 3/3 | PASS | PASS |
| Combined | 2 | 52–55 | 14–15 | 36–38 | 52 | 3/3 | PASS | PASS |

An initial two-CPU test incorrectly assumed zero consumption on entry to `main`. A diagnostic boot showed six ticks already used at the first call, consistent with the shell child loading the image through exec. A repeat also showed that ten wall ticks can consume the original 15-tick fork allowance on SMP. The revised test uses a wider fork allowance, checks reset independently, forks before the small-limit checks and allows more time for the explicit exec case. Both patches were reapplied to clean checkouts and rebuilt for the measurements above. Regression runs used the same kernel and upstream test code, verified by comparing the loadable binary contents with `objcopy -O binary` across the test revision.

In a separate instrumented two-CPU combined boot, the priority-10 busy worker first hit its limit at 12 cumulative local ticks with 10 ticks recorded in its 100-tick slice. The exec worker hit 50 with 48 recorded in its slice. The diagnostic also recorded further kernel samples during deferred termination (up to 16 for the busy worker). Printing inside the timer handler affects timing. The cap determines when xv6 marks the process killed, with no guarantee of immediate completion of kernel cleanup. The diagnostic logging is excluded from both patches.

Both builds booted to the shell on one and two CPUs. In all four configurations the original `forktest` printed `fork test OK` and upstream `usertests` printed `ALL TESTS PASSED`. No kernel panic was observed.
