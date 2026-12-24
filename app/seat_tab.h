#ifndef B18_APP_SEAT_TAB_H
#define B18_APP_SEAT_TAB_H

#include "portal_process.h"
#include "course_catalog.h"

#include <QWidget>

#include <unordered_map>

class QComboBox;
class QLabel;
class QPushButton;
class QProgressBar;
class QTableWidget;
class QTableWidgetItem;

namespace b18::app { class PerformanceChart; }

namespace b18::seat {

class SeatTab : public QWidget {
    Q_OBJECT
public:
    explicit SeatTab(const QString& fifoDirectory, QWidget* parent = nullptr, app::WorkerGroup* group = nullptr);
    bool workerRunning() const { return process_.pid() > 0; }
    bool removeRegistration(const ipc::Frame& request) { return process_.submit(request); }

signals:
    // Cumulative allocation decisions and jobs waiting for the allocator.
    void allocationProgress(qulonglong processed, qulonglong pending);
    void allocationReceived(const b18::ipc::Frame& frame);
    void waitlistPositionChanged(qulonglong requestId, qulonglong position);
    void workerStopped();

private:
    void receive(const ipc::Frame& frame);
    void showOutcome(const ipc::Message& result);
    void stopped(int status);
    void setRunning(bool running);

    app::WorkerProcess process_;
    std::unordered_map<std::uint64_t, int> rows_;
    std::unordered_map<std::uint64_t, QTableWidgetItem*> waitingRows_;
    QComboBox* policy_;
    QPushButton* benchmark_;
    QPushButton* refresh_;
    QLabel* pid_;
    QLabel* activity_;
    QLabel* queue_;
    QLabel* deliveries_;
    QLabel* status_;
    std::array<QLabel*, b18::courses.size()> availability_{};
    std::array<QLabel*, b18::courses.size()> utilization_{};
    std::array<QProgressBar*, b18::courses.size()> capacity_{};
    QTableWidget* courses_;
    QTableWidget* requests_;
    QTableWidget* waitlist_;
    app::PerformanceChart* chart_;
};

} // namespace b18::seat

#endif
