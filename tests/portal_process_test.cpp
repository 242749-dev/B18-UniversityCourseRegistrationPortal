#include "portal_process.h"
#include "student_portal/control.h"

#include <QCoreApplication>
#include <QTimer>

#include <csignal>
#include <sys/wait.h>

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    signal(SIGPIPE, SIG_IGN);
    b18::portal::PortalProcess process;
    pid_t child = -1;
    bool killed = false;

    QObject::connect(&process, &b18::portal::PortalProcess::frameReceived,
                     &application, [&](const b18::ipc::Frame& frame) {
        const auto stats = b18::portal::decodeControl(frame);
        if (stats && stats->type == b18::portal::ControlType::Stats && !killed) {
            killed = kill(child, SIGKILL) == 0;
        }
    });
    QObject::connect(&process, &b18::portal::PortalProcess::exited, &application, [&](int status) {
        int remaining = 0;
        const bool reaped = waitpid(child, &remaining, WNOHANG) < 0 && errno == ECHILD;
        application.exit(killed && process.pid() < 0 && reaped && status >= 0
                             && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL ? 0 : 1);
    });

    if (!process.start()) {
        return 1;
    }
    child = process.pid();
    if (child <= 0) {
        return 1;
    }
    QTimer::singleShot(5000, &application, [&] { application.exit(1); });
    return application.exec();
}
