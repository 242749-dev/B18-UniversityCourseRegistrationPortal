#include "worker_group.h"

#include <QDir>

#include <algorithm>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

namespace b18::app {

bool WorkerGroup::healthy() const
{
    return std::all_of(ready_.begin(), ready_.end(), [](bool ready) { return ready; });
}

bool WorkerGroup::settled() const
{
    const auto expected = pauseRequested_ ? WorkerState::Paused : WorkerState::Running;
    return std::all_of(members_.begin(), members_.end(), [expected](const Member& member) {
        return member.state == expected;
    });
}

void WorkerGroup::joined(WorkerRole role, pid_t pid)
{
    if (pgid_ < 0) {
        pgid_ = pid;
    }
    members_[static_cast<int>(role)] = {pid, WorkerState::Starting};
    emit changed();
}

void WorkerGroup::ready(WorkerRole role)
{
    const auto index = static_cast<int>(role);
    ready_[index] = true;
    if (members_[index].state == WorkerState::Starting) {
        members_[index].state = WorkerState::Running;
    }
    emit changed();
}

void WorkerGroup::observed(WorkerRole role, int status)
{
    const auto index = static_cast<int>(role);
    members_[index].state = WIFSTOPPED(status) ? WorkerState::Paused
        : ready_[index] ? WorkerState::Running : WorkerState::Starting;
    emit changed();
}

void WorkerGroup::departed(WorkerRole role)
{
    const auto index = static_cast<int>(role);
    ready_[index] = false;
    members_[index].state = WorkerState::Exited;
    resumeMembers();
    pauseRequested_ = false;
    emit changed();
}

bool WorkerGroup::signalGroup(int signal) const
{
    if (!healthy() || pgid_ <= 1 || getpgrp() == pgid_ || members_.front().pid != pgid_) {
        return false;
    }
    for (const auto& member : members_) {
        siginfo_t exitInfo{};
        if (member.pid <= 1 || member.pid == getpid() || getpgid(member.pid) != pgid_
            || waitid(P_PID, member.pid, &exitInfo, WEXITED | WNOHANG | WNOWAIT) != 0 || exitInfo.si_pid != 0) {
            return false;
        }
    }

    // A dedicated group must contain only the workers we started.
    const QDir proc(QStringLiteral("/proc"));
    if (!proc.isReadable() || !proc.exists(QString::number(getpid()))) {
        return false;
    }
    for (const auto& entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        const auto pid = entry.toInt(&numeric);
        if (numeric && pid > 0 && getpgid(pid) == pgid_
            && std::none_of(members_.begin(), members_.end(), [pid](const Member& member) {
                return member.pid == pid;
            })) {
            return false;
        }
    }
    // Target the verified, unreaped children individually so a process
    // joining the group after verification cannot receive the signal.
    for (std::size_t index = 0; index < members_.size(); ++index) {
        const auto pid = members_[index].pid;
        if (getpgid(pid) != pgid_ || kill(pid, signal) != 0) {
            if (signal == SIGSTOP) {
                for (std::size_t stopped = 0; stopped < index; ++stopped) {
                    kill(members_[stopped].pid, SIGCONT);
                }
            }
            return false;
        }
    }
    return true;
}

bool WorkerGroup::setPaused(bool paused)
{
    const auto dispatchAt = std::chrono::steady_clock::now();
    if (!signalGroup(paused ? SIGSTOP : SIGCONT)) {
        return false;
    }
    if (!paused) {
        resumedAt_ = dispatchAt;
    }
    pauseRequested_ = paused;
    emit changed();
    return true;
}

void WorkerGroup::resumeMembers() const
{
    // These direct children remain unreaped until WorkerProcess handles them.
    // Avoid a broadcast during recovery when the leader or another member may be gone.
    for (const auto& member : members_) {
        if (member.state != WorkerState::Unavailable && member.state != WorkerState::Exited
            && getpgid(member.pid) == pgid_) {
            kill(member.pid, SIGCONT);
        }
    }
}

void WorkerGroup::resumeForShutdown()
{
    if (pauseRequested_) {
        resumedAt_ = std::chrono::steady_clock::now();
    }
    resumeMembers();
    pauseRequested_ = false;
    emit changed();
}

} // namespace b18::app
