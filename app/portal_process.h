#ifndef B18_APP_PORTAL_PROCESS_H
#define B18_APP_PORTAL_PROCESS_H

#include "ipc/pipe_channel.h"

#include <QObject>
#include <QTemporaryDir>
#include <QTimer>

#include <deque>
#include <sys/types.h>

class QSocketNotifier;

namespace b18::portal {

class PortalProcess : public QObject {
    Q_OBJECT

public:
    explicit PortalProcess(QObject* parent = nullptr);
    ~PortalProcess() override;

    bool start();
    bool submit(const ipc::Frame& frame);
    void refresh();
    pid_t pid() const { return pid_; }
    QString fifoDirectory() const { return directory_.path(); }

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

    QTemporaryDir directory_;
    ipc::FileDescriptor input_;
    ipc::FileDescriptor output_;
    ipc::FrameReader reader_;
    std::deque<ipc::Frame> outgoing_;
    QSocketNotifier* readNotifier_ = nullptr;
    QSocketNotifier* writeNotifier_ = nullptr;
    QTimer reaper_;
    bool ready_ = false;
    pid_t pid_ = -1;
};

} // namespace b18::portal

#endif
