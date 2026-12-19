# Phase 6A · xv6 baseline

Use **MIT xv6-public (32-bit x86)** at commit `eeb7b415dbcb12cc362d0783e41c3d1f44066b17` for the team's Phase 6 work. The commit is dated 2020-08-10. Checkout, kernel build, and guest disk images live in the ignored `xv6/upstream/` directory next to this guide. [Pinned upstream commit](https://github.com/mit-pdos/xv6-public/commit/eeb7b415dbcb12cc362d0783e41c3d1f44066b17)

The available B18 checkouts, project history, Ubuntu user document and download locations, and shared installation and mount directories contained no identifiable instructor xv6 materials. The course's architecture remains unconfirmed. MIT offers the historical x86 tree and the maintained 64-bit RISC-V tree. The x86 baseline was chosen because the current Ubuntu host can build, boot, and debug it with its installed tools. If instructor materials become available, use the exact supplied tree and recheck this plan's syscall table and scheduler paths before writing patches. [MIT xv6-public](https://github.com/mit-pdos/xv6-public) · [MIT xv6-riscv](https://github.com/mit-pdos/xv6-riscv)

## Tools on Ubuntu

The verified host was Ubuntu 20.04.6 LTS on x86-64.

| Tool | Verified version or capability |
| --- | --- |
| GCC | 9.4.0 with freestanding `-m32` output |
| GNU Binutils | 2.34 with `elf_i386` linking and x86 disassembly |
| GNU Make | 4.2.1 |
| QEMU | 4.2.1 with `qemu-system-i386` and TCG |
| GDB | 9.2 with an i386 remote breakpoint in kernel `main` |
| Git and Perl | Git 2.25.1 and Perl 5.30.0 |

Every selected tool was already installed on the audited host. On another Ubuntu machine, install any missing tools from this set.

```sh
sudo apt update
sudo apt install build-essential binutils git perl qemu-system-x86 gdb
```

This checkout builds with freestanding 32-bit objects and its own user libraries. The verified host built it without `gcc-multilib`. Use the verified Ubuntu and compiler versions to reproduce the build if a different GCC release rejects the historical source under upstream's `-Werror`.

## Checkout, build, and boot

Run these commands from the B18 repository root. Clone once per machine. In the existing local checkout, start at the checkout verification line.

```sh
cd xv6
git clone --no-checkout https://github.com/mit-pdos/xv6-public.git upstream
cd upstream
git checkout --detach eeb7b415dbcb12cc362d0783e41c3d1f44066b17
test "$(git rev-parse HEAD)" = eeb7b415dbcb12cc362d0783e41c3d1f44066b17
git status --short
make -j 4 TOOLPREFIX= xv6.img fs.img
file kernel
TMPDIR=/tmp make TOOLPREFIX= QEMU=qemu-system-i386 CPUS=1 \
  QEMUEXTRA='-accel tcg -nic none -snapshot' qemu-nox
```

The build should produce a 32-bit i386 ELF `kernel` with debug symbols, the boot disk `xv6.img`, and the filesystem disk `fs.img`. At the `$` prompt, run the following smoke checks. `wc` should print `1 1 12 note` and `forktest` should print `fork test OK`.

```text
ls
echo B18-shell-ok
mkdir b18check
cd b18check
/echo B18Baseline > note
/cat note
/wc note
/grep B18 note
/rm note
cd /
rm b18check
forktest
```

Press **Ctrl+A**, then **X** to exit QEMU. Snapshot mode discards guest disk writes. Repeat with `CPUS=2` for the multiprocessor smoke check. Both runs reached `init: starting sh`, passed the commands above, and exited QEMU successfully on the verified host.

For a debugger run, start QEMU from the upstream directory in one terminal and connect from another. `hbreak main` stops at the kernel entry into C after the bootloader loads it.

```sh
TMPDIR=/tmp make TOOLPREFIX= QEMU=qemu-system-i386 CPUS=1 GDBPORT=26000 \
  QEMUGDB='-gdb tcp:127.0.0.1:26000' \
  QEMUEXTRA='-accel tcg -nic none -snapshot' qemu-nox-gdb
```

```sh
gdb -nx kernel -ex 'target remote 127.0.0.1:26000' -ex 'hbreak main' -ex continue
```

## Proposed syscall contract

The pinned `syscall.h` uses IDs 1 through 21. Reserve the next three numbers for B18. Each proposed call applies to the calling process, returns `0` on success, and returns `-1` for an invalid argument without changing the settings.

| ID | Owner | Interface | Proposed behavior |
| --- | --- | --- | --- |
| 22 | Ahmed | `setpriority(int priority)` | Range 0–10, with 10 highest and 5 the default. Dispatch the highest-priority runnable process and rotate among peers at the same priority. Priority takes effect at the next dispatch decision. [Phase 6B implementation and results](PRIORITY.md) |
| 23 | Ayan | `setquantum(int ticks)` | Range 1–100 timer ticks, with a one-tick default. Apply the new quantum on the process's next dispatch. A dispatch starts a fresh slice. |
| 24 | Bilal | `setcpulimit(int ticks)` | A positive value caps cumulative CPU ticks since process creation. Zero means unlimited. Reject negative values and finite limits at or below the ticks already consumed. Sleep time is excluded. |

Ayan’s standalone patch and combined priority test results are documented in the [Phase 6C guide](QUANTUM.md).

[Phase 6D CPU limits](CPULIMIT.md) includes standalone and combined patches for the pinned baseline, with QEMU results.

### Scheduler and integration strategy

- Create one shared foundation commit in the implementation phase. One maintainer owns syscall numbers, dispatch registration, user declarations and assembly stubs in `syscall.h`, `syscall.c`, `user.h`, and `usys.S`. The same commit owns shared fields and initialization, the scheduler selection and timer hooks, and build entries for separately owned implementations and tests. Until each implementation lands, its handler returns `-1` and the kernel retains its default scheduling behavior.
- On that common commit, Ahmed owns runnable-process selection and equal-priority rotation. Ayan owns per-dispatch slice accounting and its preemption decision. Bilal owns cumulative CPU accounting and the budget-exhaustion decision. Each changes only the corresponding policy and its tests. The shared scheduler and timer paths call those policies through the agreed hooks.
- Make process selection and state changes under `ptable.lock`. Keep the equal-priority rotation cursor under the same lock. Initialize defaults when allocating a process slot. In `fork`, inherit settings and start the child's slice and CPU counter at zero. `exec` retains settings and accumulated CPU time.
- Account once per local APIC timer interrupt for the current `RUNNING` process, including when that process runs on CPU 1. Keep the CPU-0 wall-clock `ticks` path for sleep and uptime; release `tickslock` before taking `ptable.lock` for process accounting. Use one timer decision in `trap.c`. CPU-limit exhaustion takes precedence over slice expiry and marks the process killed. Use the existing safe killed-process checks for exit, with kernel-mode exit deferred to a safe return path. Release accounting locks before yielding.
- Test each patch alone on the shared foundation. Ahmed checks valid and invalid priorities, ordering, and tie rotation. Ayan checks slice expiry, yield or sleep followed by a fresh slice, and invalid quanta. Bilal checks CPU-bound exhaustion, sleep exclusion, invalid limits, and fork and exec behavior. For the combined run, first verify ordering with `CPUS=1`, then repeat with `CPUS=2` to check accounting across CPUs and concurrent dispatch. Verify that a high-priority job still hits its CPU limit with a long quantum and that the default settings boot and pass the shell checks.

### Patch workflow for the implementation phase

The Phase 6B priority patch applies directly to the pinned MIT commit. The workflow below describes the planned shared foundation for integrating the three features. [Apply the individual priority patch](PRIORITY.md#apply-and-run)

Use a separate branch for each contributor, all rooted at the exact shared foundation commit above the pinned MIT baseline. Distribute that commit by a Git ref so the three branches share its object ID. Set `shared` to that commit and run from `xv6/upstream`. This example shows Ahmed's branch and the later combined branch.

```sh
shared=PASTE_SHARED_FOUNDATION_COMMIT_HERE
git merge-base --is-ancestor eeb7b415dbcb12cc362d0783e41c3d1f44066b17 "$shared"
git worktree add -b b18/setpriority ../worktrees/setpriority "$shared"
# Ayan uses b18/setquantum and Bilal uses b18/setcpulimit.

# After committing and testing the individual patch, export it for review.
git -C ../worktrees/setpriority format-patch --stdout "$shared"..HEAD > /tmp/22-setpriority.patch
# Repeat for /tmp/23-setquantum.patch and /tmp/24-setcpulimit.patch.

# Apply the three reviewed patch files in syscall-number order.
git worktree add -b b18/scheduler-integration ../worktrees/combined "$shared"
git -C ../worktrees/combined am --3way \
  /tmp/22-setpriority.patch /tmp/23-setquantum.patch /tmp/24-setcpulimit.patch
make -C ../worktrees/combined -j 4 TOOLPREFIX= xv6.img fs.img
```

Test an individual patch by applying just that patch to a fresh worktree at `$shared` with `git am --3way`, then build and boot using the same commands. Use `git am --abort` to return to the worktree's pre-apply state if a patch conflicts. Review shared-file conflicts against the number and scheduler ownership rules before retrying.
