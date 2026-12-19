#pragma once

#include "worker_group.h"

#include <QSet>
#include <QTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class QSpinBox;

namespace b18::portal { class PortalTab; }

namespace b18::app {

class RegistrationSurge : public QWidget {
    Q_OBJECT

public:
    RegistrationSurge(portal::PortalTab& portal, WorkerGroup& workers, QWidget* parent = nullptr);
    void finishSubmitting();

private:
    void generate();
    void updateControls();
    void setPaused(bool paused);

    portal::PortalTab& portal_;
    WorkerGroup& workers_;
    QTimer generator_;
    QSet<qulonglong> pending_;
    std::uint64_t nextStudent_ = std::uint64_t{1} << 63;
    int requested_ = 0;
    int submitted_ = 0;
    int resolved_ = 0;
    int interrupted_ = 0;
    bool closing_ = false;

    QSpinBox* count_;
    QPushButton* start_;
    QPushButton* pause_;
    QPushButton* resume_;
    QPushButton* stop_;
    QLabel* progress_;
    QLabel* groupStatus_;
    QLabel* message_;
    std::array<QLabel*, 3> workerStatus_;
};

} // namespace b18::app
