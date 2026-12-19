#ifndef B18_APP_PORTAL_PROCESS_H
#define B18_APP_PORTAL_PROCESS_H

#include "ipc/pipe_channel.h"
#include "worker_group.h"

#include <QObject>
#include <QTemporaryDir>
#include <QTimer>

#include <deque>
#include <memory>
#include <sys/types.h>

class QSocketNotifier;

namespace b18::app {

class WorkerProcess : public QObject {
    Q_OBJECT

public:
    using ReadyFrame = bool (*)(const ipc::Frame&);

    WorkerProcess(const QString& executable, int refreshSignal, ReadyFrame readyFrame,
                  const QString& directory = {}, QObject* parent = nullptr);
    ~WorkerProcess() override;

    bool start(WorkerGroup* group = nullptr, WorkerRole role = WorkerRole::Portal);
    bool submit(const ipc::Frame& frame);
    void refresh();
    pid_t pid() const { return pid_; }
    QString fifoDirectory() const { return fifoDirectory_; }

signals:
    void frameReceived(const b18::ipc::Frame& frame);
    void channelError(const QString& description);
    void exited(int waitStatus);

private:
    void drain();
    void flush();
    void reap();
    void closeInput();
    void closeOutput();
    void stop();

    std::unique_ptr<QTemporaryDir> ownedDirectory_;
    QString fifoDirectory_;
    QString executable_;
    int refreshSignal_;
    ReadyFrame readyFrame_;
    ipc::FileDescriptor input_;
    ipc::FileDescriptor output_;
    ipc::FrameReader reader_;
    std::deque<ipc::Frame> outgoing_;
    QSocketNotifier* readNotifier_ = nullptr;
    QSocketNotifier* writeNotifier_ = nullptr;
    QTimer reaper_;
    WorkerGroup* group_ = nullptr;
    WorkerRole role_ = WorkerRole::Portal;
    bool paused_ = false;
    bool ready_ = false;
    pid_t pid_ = -1;
};

} // namespace b18::app

namespace b18::portal {

class PortalProcess : public app::WorkerProcess {
public:
    explicit PortalProcess(QObject* parent = nullptr);
};

} // namespace b18::portal

#endif
