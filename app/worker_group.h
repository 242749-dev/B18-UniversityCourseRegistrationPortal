#pragma once

#include <QObject>

#include <array>
#include <chrono>
#include <sys/types.h>

namespace b18::app {

enum class WorkerRole { Portal, Seat, Clash };
enum class WorkerState { Unavailable, Starting, Running, Paused, Exited };

class WorkerGroup : public QObject {
    Q_OBJECT

public:
    struct Member {
        pid_t pid = -1;
        WorkerState state = WorkerState::Unavailable;
    };

    pid_t id() const { return pgid_; }
    const std::array<Member, 3>& members() const { return members_; }
    bool healthy() const;
    bool paused() const { return pauseRequested_; }
    std::chrono::steady_clock::time_point resumedAt() const { return resumedAt_; }
    bool settled() const;
    bool setPaused(bool paused);
    void resumeForShutdown();

signals:
    void changed();

private:
    friend class WorkerProcess;

    void joined(WorkerRole role, pid_t pid);
    void ready(WorkerRole role);
    void observed(WorkerRole role, int status);
    void departed(WorkerRole role);
    bool signalGroup(int signal) const;
    void resumeMembers() const;

    std::array<Member, 3> members_{};
    std::array<bool, 3> ready_{};
    pid_t pgid_ = -1;
    bool pauseRequested_ = false;
    std::chrono::steady_clock::time_point resumedAt_{};
};

} // namespace b18::app
