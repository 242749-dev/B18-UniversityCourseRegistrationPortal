#include "registration_window.h"

#include "ipc/pipe_channel.h"

#include <QApplication>
#include <QSocketNotifier>
#include <QPushButton>
#include <QString>
#include <QStackedWidget>
#include <QTimer>

#include <csignal>
#include <iostream>
#include <sys/signalfd.h>

int main(int argc, char* argv[])
{
    sigset_t interrupt;
    sigemptyset(&interrupt);
    sigaddset(&interrupt, SIGINT);
    if (sigprocmask(SIG_BLOCK, &interrupt, nullptr) != 0 || signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        std::cerr << "Could not configure application signals\n";
        return 1;
    }
    b18::ipc::FileDescriptor signalFd(signalfd(-1, &interrupt, SFD_CLOEXEC | SFD_NONBLOCK));
    if (!signalFd) {
        std::cerr << "Could not monitor application interrupts\n";
        return 1;
    }

    QApplication application(argc, argv);
    b18::app::RegistrationWindow window;
    QSocketNotifier interrupts(signalFd.get(), QSocketNotifier::Read);
    QObject::connect(&interrupts, &QSocketNotifier::activated, &application, [&window, &signalFd] {
        signalfd_siginfo info{};
        if (read(signalFd.get(), &info, sizeof(info)) == sizeof(info)) {
            window.close();
        }
    });
    window.show();

    if (application.arguments().contains(QStringLiteral("--smoke-test"))) {
        auto* pages = window.findChild<QStackedWidget*>(QStringLiteral("modulePages"));
        QTimer::singleShot(0, &window, [&application, &window, pages] {
            if (!window.isVisible() || !pages || pages->count() != 4) {
                application.exit(1);
                return;
            }
            for (int index = 0; index < pages->count(); ++index) {
                auto* navigation = window.findChild<QPushButton*>(QStringLiteral("moduleNav%1").arg(index));
                if (!navigation) {
                    application.exit(1);
                    return;
                }
                navigation->click();
                if (!navigation->isChecked() || pages->currentIndex() != index || !pages->currentWidget()->isVisible()) {
                    application.exit(1);
                    return;
                }
            }
            application.quit();
        });
    }

    return application.exec();
}
