#include "portal_process.h"

#include "student_portal/control.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSocketNotifier>

#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>

namespace b18::app {

using ipc::FileDescriptor;
using ipc::IoResult;

WorkerProcess::WorkerProcess(const QString& executable, int refreshSignal, ReadyFrame readyFrame,
                             const QString& directory, QObject* parent)
    : QObject(parent), fifoDirectory_(directory), executable_(executable), refreshSignal_(refreshSignal),
      readyFrame_(readyFrame)
{
    if (directory.isEmpty()) {
        ownedDirectory_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/b18-portal-XXXXXX"));
        fifoDirectory_ = ownedDirectory_->path();
    }
    connect(&reaper_, &QTimer::timeout, this, &WorkerProcess::reap);
}

WorkerProcess::~WorkerProcess()
{
    stop();
}

bool WorkerProcess::start(WorkerGroup* group, WorkerRole role)
{
    if (pid_ > 0 || (group && group->members()[static_cast<int>(role)].pid > 0)) {
        return false;
    }
    if (ownedDirectory_) {
        const auto createFifo = [this](const QString& name) {
            return mkfifo(QFile::encodeName(ownedDirectory_->filePath(name)).constData(), 0600) == 0;
        };
        if (!ownedDirectory_->isValid() || !createFifo(QStringLiteral("portal_to_clash"))
            || !createFifo(QStringLiteral("clash_to_seat")) || !createFifo(QStringLiteral("seat_to_portal"))) {
            emit channelError(tr("Could not create the private worker FIFOs."));
            return false;
        }
    }

    int toWorker[2];
    if (pipe2(toWorker, O_CLOEXEC | O_NONBLOCK) != 0) {
        emit channelError(tr("Could not open the worker input pipe."));
        return false;
    }
    FileDescriptor childInput(toWorker[0]);
    FileDescriptor parentOutput(toWorker[1]);

    int fromWorker[2];
    if (pipe2(fromWorker, O_CLOEXEC | O_NONBLOCK) != 0) {
        emit channelError(tr("Could not open the worker output pipe."));
        return false;
    }
    FileDescriptor parentInput(fromWorker[0]);
    FileDescriptor childOutput(fromWorker[1]);

    const auto executable = QFile::encodeName(QCoreApplication::applicationDirPath()
                                              + QStringLiteral("/") + executable_);
    const auto fifoPath = QFile::encodeName(fifoDirectory_);
    const char* const executablePath = executable.constData();
    char* const arguments[]{const_cast<char*>(executablePath), const_cast<char*>(fifoPath.constData()), nullptr};
    const int childReadFd = childInput.get();
    const int childWriteFd = childOutput.get();

    const pid_t groupId = group ? group->id() : -1;
    pid_ = fork();
    if (pid_ == 0) {
        if (group && setpgid(0, groupId > 0 ? groupId : 0) != 0) {
            _exit(126);
        }
        if (dup2(childReadFd, STDIN_FILENO) < 0 || dup2(childWriteFd, STDOUT_FILENO) < 0
            || fcntl(STDIN_FILENO, F_SETFD, 0) < 0 || fcntl(STDOUT_FILENO, F_SETFD, 0) < 0) {
            _exit(126);
        }
        execv(executablePath, arguments);
        _exit(127);
    }
    if (pid_ < 0) {
        emit channelError(tr("Could not fork %1.").arg(executable_));
        return false;
    }

    paused_ = false;
    if (group) {
        const pid_t target = groupId > 0 ? groupId : pid_;
        // The child also calls setpgid before exec. If exec won the race,
        // the parent can verify the membership the child already established.
        if ((setpgid(pid_, target) != 0 && errno != EACCES) || getpgid(pid_) != target) {
            stop();
            emit channelError(tr("Could not place %1 in the worker process group.").arg(executable_));
            return false;
        }
        group_ = group;
        role_ = role;
        group_->joined(role_, pid_);
    }

    childInput.reset();
    childOutput.reset();
    input_ = std::move(parentInput);
    output_ = std::move(parentOutput);
    readNotifier_ = new QSocketNotifier(input_.get(), QSocketNotifier::Read, this);
    writeNotifier_ = new QSocketNotifier(output_.get(), QSocketNotifier::Write, this);
    writeNotifier_->setEnabled(false);
    connect(readNotifier_, &QSocketNotifier::activated, this, &WorkerProcess::drain);
    connect(writeNotifier_, &QSocketNotifier::activated, this, &WorkerProcess::flush);
    reaper_.start(40);
    return true;
}

bool WorkerProcess::submit(const ipc::Frame& frame)
{
    if (!output_) {
        return false;
    }
    outgoing_.push_back(frame);
    flush();
    return static_cast<bool>(output_);
}

void WorkerProcess::refresh()
{
    if (ready_ && !paused_ && pid_ > 0) {
        kill(pid_, refreshSignal_);
    }
}

void WorkerProcess::drain()
{
    // A live worker gets a bounded turn in the Qt event loop. After waitpid,
    // drain all remaining frames before closing the pipe and reporting exit.
    for (int count = 0; input_ && (pid_ < 0 || count < 128); ++count) {
        const auto result = reader_.next(input_.get());
        if (result == IoResult::WouldBlock) {
            return;
        }
        if (result != IoResult::FrameReady) {
            if (result != IoResult::Closed) {
                emit channelError(tr("The worker output pipe ended with an incomplete or unreadable frame."));
            }
            closeInput();
            closeOutput();
            return;
        }
        if (pid_ > 0 && !ready_ && readyFrame_(reader_.frame())) {
            ready_ = true;
            if (group_) {
                group_->ready(role_);
            }
        }
        emit frameReceived(reader_.frame());
    }
}

void WorkerProcess::flush()
{
    while (output_ && !outgoing_.empty()) {
        const auto result = ipc::writeFrame(output_.get(), outgoing_.front());
        if (result == IoResult::WouldBlock) {
            writeNotifier_->setEnabled(true);
            return;
        }
        if (result != IoResult::FrameReady) {
            closeOutput();
            emit channelError(tr("The worker input pipe disconnected."));
            return;
        }
        outgoing_.pop_front();
    }
    if (writeNotifier_) {
        writeNotifier_->setEnabled(false);
    }
}

void WorkerProcess::reap()
{
    if (pid_ <= 0) {
        return;
    }
    int status = 0;
    const pid_t result = waitpid(pid_, &status, WNOHANG | WUNTRACED | WCONTINUED);
    if (result == pid_ && (WIFSTOPPED(status) || WIFCONTINUED(status))) {
        paused_ = WIFSTOPPED(status);
        if (group_) {
            group_->observed(role_, status);
        }
        return;
    }
    if (result == pid_ || (result < 0 && errno == ECHILD)) {
        pid_ = -1;
        reaper_.stop();
        drain();
        closeInput();
        closeOutput();
        if (group_) {
            group_->departed(role_);
        }
        emit exited(result < 0 ? -1 : status);
    }
}

void WorkerProcess::closeInput()
{
    if (readNotifier_) {
        readNotifier_->setEnabled(false);
    }
    input_.reset();
}

void WorkerProcess::closeOutput()
{
    if (writeNotifier_) {
        writeNotifier_->setEnabled(false);
    }
    output_.reset();
    outgoing_.clear();
    ready_ = false;
}

void WorkerProcess::stop()
{
    reaper_.stop();
    closeOutput();
    closeInput();
    if (pid_ <= 0) {
        return;
    }

    kill(pid_, SIGCONT);
    kill(pid_, SIGINT);
    int status;
    for (int attempt = 0; attempt < 50; ++attempt) {
        const auto result = waitpid(pid_, &status, WNOHANG);
        if (result == pid_ || (result < 0 && errno != EINTR)) {
            pid_ = -1;
            if (group_) {
                group_->departed(role_);
            }
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    kill(pid_, SIGKILL);
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
    }
    pid_ = -1;
    if (group_) {
        group_->departed(role_);
    }
}

} // namespace b18::app

namespace b18::portal {

PortalProcess::PortalProcess(QObject* parent)
    : WorkerProcess(QStringLiteral("b18_portal_worker"), SIGUSR1, [](const ipc::Frame& frame) {
        const auto control = decodeControl(frame);
        return control && control->type == ControlType::Stats;
    }, {}, parent)
{
}

} // namespace b18::portal
