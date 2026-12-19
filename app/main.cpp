#include "clash_tab.h"
#include "portal_tab.h"
#include "seat_tab.h"

#include <QApplication>
#include <QMainWindow>
#include <QSocketNotifier>
#include <QString>
#include <QTabWidget>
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
    QSocketNotifier interrupts(signalFd.get(), QSocketNotifier::Read);
    QObject::connect(&interrupts, &QSocketNotifier::activated, &application, [&application, &signalFd] {
        signalfd_siginfo info{};
        if (read(signalFd.get(), &info, sizeof(info)) == sizeof(info)) {
            application.quit();
        }
    });
    QMainWindow window;
    window.setWindowTitle(QStringLiteral("B18 University Course Registration Portal"));
    window.resize(1200, 740);

    auto* tabs = new QTabWidget(&window);
    auto* portal = new b18::portal::PortalTab(tabs);
    tabs->addTab(portal, QStringLiteral("Student Portal"));
    auto* seat = new b18::seat::SeatTab(portal->fifoDirectory(), tabs);
    tabs->addTab(seat, QStringLiteral("Seat Allocator"));
    auto* clash = new b18::clash::ClashTab(portal->fifoDirectory(), tabs);
    QObject::connect(portal, &b18::portal::PortalTab::allocationReceived, clash, &b18::clash::ClashTab::settle);
    QObject::connect(seat, &b18::seat::SeatTab::workerStopped, portal, &b18::portal::PortalTab::registrationUnavailable);
    QObject::connect(clash, &b18::clash::ClashTab::workerStopped, portal, &b18::portal::PortalTab::registrationUnavailable);
    if (!seat->workerRunning() || !clash->workerRunning()) {
        portal->registrationUnavailable();
    }
    tabs->addTab(clash, QStringLiteral("Timetable Clash Checker"));
    window.setCentralWidget(tabs);
    window.show();

    if (application.arguments().contains(QStringLiteral("--smoke-test"))) {
        QTimer::singleShot(0, &window, [&application, &window, tabs] {
            if (!window.isVisible() || tabs->count() != 3) {
                application.exit(1);
                return;
            }
            for (int index = 0; index < tabs->count(); ++index) {
                tabs->setCurrentIndex(index);
                if (!tabs->currentWidget()->isVisible()) {
                    application.exit(1);
                    return;
                }
            }
            application.quit();
        });
    }

    const int result = application.exec();
    // The Student Portal owns the FIFO directory shared by all three workers.
    delete clash;
    delete seat;
    return result;
}
