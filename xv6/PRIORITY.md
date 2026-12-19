# Phase 6B · Process priority

Muhammad Ahmed Rathore implemented `setpriority(int priority)` as syscall **22** in the [individual priority patch](patches/22-setpriority.patch). The patch is a Git diff against MIT xv6-public commit `eeb7b415dbcb12cc362d0783e41c3d1f44066b17`. The unmodified checkout and host tool versions are documented in [Phase 6A](README.md).

## Behavior

- Priorities are integers from **0 through 10**. Higher values run first, and the default is **5**. The call applies to the calling process and returns `0` on success. An unreadable argument or a value outside the range returns `-1` without changing the priority.
- Each new process slot starts at 5. A successful `fork` copies the parent's priority before publishing the child as runnable. `exec` replaces the address space of the same process and retains its priority. Reusing a reaped slot goes through the same initialization.
- While holding `ptable.lock`, each CPU finds the highest priority among runnable processes. It then selects from that priority using a shared round-robin cursor for that level. The scheduler advances the cursor and changes the selected process to `RUNNING` before another CPU can select it. A dispatch at another priority leaves the cursor for equal-priority peers intact.
- Normal context switching, sleep, wakeup, exit, and wait follow the upstream paths. The new priority takes effect at the next dispatch decision. With strict priority scheduling, a continuously runnable higher-priority process can starve lower-priority processes on one CPU.
- IDs 23 and 24 remain reserved for the time quantum and CPU limit. The priority patch owns the runnable-process selection. The existing timer yield still determines when a CPU revisits that selection. Later quantum and CPU-limit patches can add their accounting and preemption decisions to the timer path and place per-dispatch setup beside the transition to `RUNNING`.

## Apply and run

From the B18 repository root, create a fresh worktree from the pinned clone in `xv6/upstream`. The Phase 6A checkout remains available for baseline comparisons.

```sh
baseline=eeb7b415dbcb12cc362d0783e41c3d1f44066b17
mkdir -p xv6/worktrees
git -C xv6/upstream worktree add --detach ../worktrees/apply-priority "$baseline"
cd xv6/worktrees/apply-priority
test "$(git rev-parse HEAD)" = "$baseline"
git apply --check --whitespace=error-all ../../patches/22-setpriority.patch
git apply --whitespace=error-all ../../patches/22-setpriority.patch
make -j 4 TOOLPREFIX= xv6.img fs.img
TMPDIR=/tmp make TOOLPREFIX= QEMU=qemu-system-i386 CPUS=1 \
  QEMUEXTRA='-accel tcg -nic none -snapshot' qemu-nox
```

Run `prioritytest` in the guest for the single-CPU policy assertions. Reboot with `CPUS=2` and run `prioritytest smp` to confirm that both competitors progress when two CPUs are available. Run `forktest` and `usertests` for upstream coverage. Exit QEMU with **Ctrl+A**, then **X**. Use a fresh snapshot boot for each run of `usertests`, which writes a marker to the guest filesystem.

To regenerate the patch from an edited priority worktree, mark the new source file with `git add --intent-to-add prioritytest.c` and export `git diff --full-index "$baseline" --` to `../../patches/22-setpriority.patch`. Run `git diff --check "$baseline"` in the source worktree and verify the exported patch against a fresh checkout.

## Verification

`prioritytest` uses a pipe gate to release two CPU-bound child processes against a common 16-tick deadline. It reports completed work batches. The single-CPU mode checks the 0 and 10 boundaries, brackets the default between 4 and 6, and checks that both workers progress at equal priority. It also checks that invalid calls preserve priority, a forked child inherits its setting, an exec'd child retains it, and both children can exit and be reaped. The two-CPU mode checks that both workers progress in each scenario.

The exported patch applied with strict whitespace checking and built both disk images in a fresh worktree. QEMU 4.2.1 completed three boots per CPU configuration, with two passing priority test runs per boot. Every boot also passed `forktest` and the shell file creation, readback, and deletion checks. The Qt suite passed all 15 tests.

| QEMU configuration | Case | Completed CPU batches in one 16-tick run |
| --- | --- | --- |
| One CPU | Priorities 0 and 10 | 0 and 875 |
| One CPU | Equal priority 7 | 246 and 288 |
| Two CPUs | Priorities 0 and 10 | 429 and 318 |

On one CPU, priority 10 used the entire contested window in every run of the boundary test. On two CPUs, a lower-priority runnable job can use the second CPU while the higher-priority job runs on the first. Batch counts measure work completed during this test and vary with emulation speed.
