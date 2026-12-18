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

namespace b18::portal {

using ipc::FileDescriptor;
using ipc::IoResult;

PortalProcess::PortalProcess(QObject* parent)
    : QObject(parent), directory_(QDir::tempPath() + QStringLiteral("/b18-portal-XXXXXX"))
{
    connect(&reaper_, &QTimer::timeout, this, &PortalProcess::reap);
}

PortalProcess::~PortalProcess()
{
    stop();
}

bool PortalProcess::start()
{
    const auto path = [this](const QString& name) {
        return QFile::encodeName(directory_.filePath(name));
    };
    if (!directory_.isValid()
        || mkfifo(path(QStringLiteral("portal_to_clash")).constData(), 0600) != 0
        || mkfifo(path(QStringLiteral("seat_to_portal")).constData(), 0600) != 0) {
        emit channelError(tr("Could not create the private worker FIFOs."));
        return false;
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
                                              + QStringLiteral("/b18_portal_worker"));
    const auto fifoPath = QFile::encodeName(directory_.path());
    const char* const executablePath = executable.constData();
    char* const arguments[]{const_cast<char*>(executablePath), const_cast<char*>(fifoPath.constData()), nullptr};
    const int childReadFd = childInput.get();
    const int childWriteFd = childOutput.get();

    pid_ = fork();
    if (pid_ == 0) {
        if (dup2(childReadFd, STDIN_FILENO) < 0 || dup2(childWriteFd, STDOUT_FILENO) < 0
            || fcntl(STDIN_FILENO, F_SETFD, 0) < 0 || fcntl(STDOUT_FILENO, F_SETFD, 0) < 0) {
            _exit(126);
        }
        execv(executablePath, arguments);
        _exit(127);
    }
    if (pid_ < 0) {
        emit channelError(tr("Could not fork the Student Portal worker."));
        return false;
    }

    childInput.reset();
    childOutput.reset();
    input_ = std::move(parentInput);
    output_ = std::move(parentOutput);
    readNotifier_ = new QSocketNotifier(input_.get(), QSocketNotifier::Read, this);
    writeNotifier_ = new QSocketNotifier(output_.get(), QSocketNotifier::Write, this);
    writeNotifier_->setEnabled(false);
    connect(readNotifier_, &QSocketNotifier::activated, this, &PortalProcess::drain);
    connect(writeNotifier_, &QSocketNotifier::activated, this, &PortalProcess::flush);
    reaper_.start(40);
    return true;
}

bool PortalProcess::submit(const ipc::Frame& frame)
{
    if (!output_) {
        return false;
    }
    outgoing_.push_back(frame);
    flush();
    return static_cast<bool>(output_);
}

void PortalProcess::refresh()
{
    if (ready_ && pid_ > 0) {
        kill(pid_, SIGUSR1);
    }
}

void PortalProcess::drain()
{
    for (int count = 0; count < 128 && input_; ++count) {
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
        const auto control = decodeControl(reader_.frame());
        if (control && control->type == ControlType::Stats) {
            ready_ = true;
        }
        emit frameReceived(reader_.frame());
    }
}

void PortalProcess::flush()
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

void PortalProcess::reap()
{
    if (pid_ <= 0) {
        return;
    }
    int status = 0;
    const pid_t result = waitpid(pid_, &status, WNOHANG);
    if (result == pid_ || (result < 0 && errno == ECHILD)) {
        pid_ = -1;
        reaper_.stop();
        drain();
        closeInput();
        closeOutput();
        emit exited(result < 0 ? -1 : status);
    }
}

void PortalProcess::closeInput()
{
    if (readNotifier_) {
        readNotifier_->setEnabled(false);
    }
    input_.reset();
}

void PortalProcess::closeOutput()
{
    if (writeNotifier_) {
        writeNotifier_->setEnabled(false);
    }
    output_.reset();
    outgoing_.clear();
    ready_ = false;
}

void PortalProcess::stop()
{
    reaper_.stop();
    closeOutput();
    closeInput();
    if (pid_ <= 0) {
        return;
    }

    kill(pid_, SIGINT);
    int status;
    for (int attempt = 0; attempt < 50; ++attempt) {
        const auto result = waitpid(pid_, &status, WNOHANG);
        if (result == pid_ || (result < 0 && errno != EINTR)) {
            pid_ = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    kill(pid_, SIGKILL);
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
    }
    pid_ = -1;
}

} // namespace b18::portal
