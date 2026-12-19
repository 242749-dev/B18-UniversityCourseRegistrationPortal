# Phase 6C · Process time quantum

Muhammad Ayan Ali (`242746-source`) implemented `setquantum(int ticks)` as syscall **23**. The patch applies to the unmodified MIT xv6-public x86 commit `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. [Individual patch](patches/23-setquantum.patch) · [Baseline and host requirements](README.md)

## Behavior

- `setquantum` sets the calling process's quantum to **1–100 local timer ticks**, inclusive. It returns `0` on success or `-1` for an unreadable or out-of-range argument. A rejected call preserves the previous setting. The default is **one tick**.
- The scheduler copies the configured value into the active slice and resets the consumed count every time it dispatches the process. A successful update takes effect at the next dispatch. `fork` inherits the configured value and the child starts with a fresh slice. `exec` keeps both the setting and the current slice because it runs in the same process.
- Each CPU's local APIC timer accounts once for its current `RUNNING` process, including interruptible kernel execution on its behalf. CPU 0 still updates the system clock for `sleep` and `uptime`. Process accounting acquires `ptable.lock` after the clock code releases `tickslock`, and it releases `ptable.lock` before the timer path yields. The existing killed-process checks continue to govern exit.
- Timer preemption, voluntary yield, and blocking all lead to a fresh slice on redispatch. A sleeping process consumes no ticks. Wakeup makes it eligible for dispatch, and reallocation initializes the defaults when a process slot is reused. With Ahmed's patch, the scheduler still chooses the highest-priority runnable process and rotates among equal-priority peers. A higher-priority wakeup affects the next dispatch decision, so it can wait for the current slice on a busy CPU.

## Apply and run

From the B18 repository root, use a fresh worktree from the pinned clone described in the baseline guide.

```sh
baseline=eeb7b415dbcb12cc362d0783e41c3d1f44066b17
git -C xv6/upstream worktree add --detach ../worktrees/apply-quantum "$baseline"
cd xv6/worktrees/apply-quantum
test "$(git rev-parse HEAD)" = "$baseline"
git apply --check --whitespace=error-all ../../patches/23-setquantum.patch
git apply --whitespace=error-all ../../patches/23-setquantum.patch
make -j 4 TOOLPREFIX= xv6.img fs.img
TMPDIR=/tmp make TOOLPREFIX= QEMU=qemu-system-i386 CPUS=1 \
  QEMUEXTRA='-accel tcg -nic none -snapshot' qemu-nox
```

At the guest shell run `quantumtest`, `forktest`, and `usertests`. Exit with **Ctrl+A**, then **X**. Reboot with `CPUS=2` and run `quantumtest smp`, `forktest`, and `usertests`. Use a fresh snapshot for each run of `usertests` because the suite writes a marker to the guest filesystem.

## Combine with Phase 6B

The two individual patches target the same upstream commit. Apply priority first in a separate worktree, then use a three-way apply for quantum.

```sh
baseline=eeb7b415dbcb12cc362d0783e41c3d1f44066b17
git -C xv6/upstream worktree add --detach ../worktrees/priority-quantum "$baseline"
cd xv6/worktrees/priority-quantum
git apply --index --whitespace=error-all ../../patches/22-setpriority.patch
git -c merge.conflictStyle=merge apply --3way --whitespace=error-all ../../patches/23-setquantum.patch
```

Keep both syscall registrations in `syscall.c`, `syscall.h`, `user.h`, and `usys.S`. Keep both initializations and both fork assignments in `proc.c`. In `Makefile`, keep both `UPROGS` entries and list `prioritytest.c` and `quantumtest.c` once each in `EXTRA`. The three-way merge places the quantum snapshot and reset beside the `RUNNING` transition in Ahmed's scheduler. After resolving the overlapping additions, stage those six files, run `git diff --cached --check`, and build and boot with the commands above. In the combined guest also run `prioritytest` on one CPU and `prioritytest smp` on two CPUs.

## QEMU measurements

`quantumtest` uses a CPU-bound child and an observer blocked on a pipe. The child sleeps first to start a fresh dispatch, writes its start timestamp to wake the observer, and continues executing. On one CPU, the observer measures how long it waited to run after the child sent the timestamp. The test allows one timer tick of sampling variation. With two CPUs, the observer can run on the other CPU before the child's slice expires. `uptime` provides the observer's wall-clock timestamps. The kernel uses local timer interrupts to enforce each process's slice.

The guest test checks all 100 valid values and five invalid values, including both signed integer extremes. It observes the retained setting after invalid calls and `exec`, inheritance across `fork`, the default after reaping a long-quantum process, and a fresh slice after sleeping partway through the previous one. It also checks that an update leaves the active slice intact.

In three single-CPU standalone runs, the observed delays were 1, 4, 12, and 100 wall ticks for the matching slice sizes. All three two-CPU standalone runs observed a delay of 0–1 wall ticks with a 100-tick slice. In two boots, a temporary diagnostic kernel logged expiry at 12 local timer interrupts for a 12-tick budget on **both CPU 0 and CPU 1**. It logged the 100-tick expiry on CPU 0 in one boot and CPU 1 in the other. A separate one-CPU combined check ran the observer at priority 10 and the worker at priority 0. The observer waited 12 and 100 wall ticks when the worker used those slice sizes, confirming that the higher-priority wakeup was picked up at the next dispatch. The diagnostic changes were confined to the test worktrees.

The standalone and combined builds passed on Ubuntu 20.04.6 LTS with GCC 9.4.0 and QEMU 4.2.1 using TCG and snapshot disks. All four verified boots reached the shell, passed file creation and readback checks, and exited QEMU cleanly. The upstream `usertests` suite reported `ALL TESTS PASSED` on each boot. No kernel panic or deadlock was observed in these runs.

| Build | Virtual CPUs | `quantumtest` | `prioritytest` | `forktest` | `usertests` |
| --- | ---: | --- | --- | --- | --- |
| Standalone | 1 | 3 passes | | Pass | Pass |
| Standalone | 2 | 3 passes | | Pass | Pass |
| With priority | 1 | 3 passes | Pass | Pass | Pass |
| With priority | 2 | 3 passes | Pass | Pass | Pass |
