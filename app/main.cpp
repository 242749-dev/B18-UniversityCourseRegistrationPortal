#include "portal_tab.h"
#include "seat_tab.h"

#include <QApplication>
#include <QLabel>
#include <QMainWindow>
#include <QSocketNotifier>
#include <QString>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <csignal>
#include <iostream>
#include <sys/signalfd.h>

namespace {

void addModuleTab(QTabWidget& tabs, const QString& name, const QString& description)
{
    auto* page = new QWidget(&tabs);
    auto* layout = new QVBoxLayout(page);
    auto* label = new QLabel(description, page);
    label->setWordWrap(true);
    layout->addWidget(label);
    layout->addStretch();
    tabs.addTab(page, name);
}

} // namespace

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
    addModuleTab(*tabs, QStringLiteral("Timetable Clash Checker"),
                 QStringLiteral("Timetable conflict validation · FIFO and LRU"));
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
    // The Student Portal owns the FIFO directory shared by both workers.
    delete seat;
    return result;
}
