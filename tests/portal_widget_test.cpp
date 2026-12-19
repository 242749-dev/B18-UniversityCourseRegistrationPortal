#include "portal_tab.h"

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>

#include <csignal>
#include <unistd.h>

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    if (application.arguments().size() != 2 || signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        return 1;
    }

    b18::portal::PortalTab tab;
    tab.resize(1150, 650);
    tab.show();
    const auto* pidLabel = tab.findChild<QLabel*>(QStringLiteral("portalWorkerPid"));
    auto* student = tab.findChild<QLineEdit*>(QStringLiteral("portalStudentId"));
    auto* size = tab.findChild<QSpinBox*>(QStringLiteral("portalBatchSize"));
    auto* submit = tab.findChild<QPushButton*>(QStringLiteral("portalSubmitBatch"));
    auto* benchmark = tab.findChild<QPushButton*>(QStringLiteral("portalCompare"));
    auto* requests = tab.findChild<QTableWidget*>(QStringLiteral("portalRequests"));
    auto* chart = tab.findChild<QWidget*>(QStringLiteral("portalPerformanceChart"));
    if (!pidLabel || !student || !size || !submit || !benchmark || !requests || !chart) {
        return 1;
    }

    bool submitted = false;
    bool measuring = false;
    bool bulkSubmitted = false;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &application, [&] {
        if (!submitted && submit->isEnabled()) {
            bool numeric = false;
            const auto pid = pidLabel->text().toInt(&numeric);
            if (!numeric || pid <= 0 || pid == getpid() || kill(pid, 0) != 0) {
                application.exit(1);
                return;
            }
            student->setText(QStringLiteral("700001"));
            size->setValue(3);
            submit->click();
            if (requests->rowCount() != 3) {
                application.exit(1);
                return;
            }
            for (int row = 0; row < 3; ++row) {
                if (requests->item(row, 0)->text() != QString::number(row + 1)) {
                    application.exit(1);
                    return;
                }
            }
            submitted = true;
        }
        if (submitted && !measuring) {
            for (int row = 0; row < 3; ++row) {
                if (requests->item(row, 3)->text() != QStringLiteral("Pending integration")) {
                    return;
                }
                bool measured = false;
                requests->item(row, 5)->text().toDouble(&measured);
                if (!measured) {
                    application.exit(1);
                    return;
                }
            }
            benchmark->click();
            measuring = true;
        }
        if (bulkSubmitted) {
            const bool allQueued = requests->rowCount() == 1003
                && requests->item(1002, 0)->text() == QStringLiteral("1003");
            if (!allQueued) {
                application.exit(1);
            } else if (requests->item(3, 3)->text() == QStringLiteral("Pending integration")) {
                application.exit(0);
            }
        } else if (measuring && benchmark->isEnabled() && !chart->accessibleDescription().isEmpty()) {
            const auto graph = chart->grab();
            if (graph.isNull() || !graph.save(application.arguments().at(1))) {
                application.exit(1);
                return;
            }
            size->setValue(100);
            for (int batch = 0; batch < 10; ++batch) {
                submit->click();
            }
            bulkSubmitted = true;
        }
    });
    check.start(20);
    QTimer::singleShot(7000, &application, [&] { application.exit(1); });
    return application.exec();
}
