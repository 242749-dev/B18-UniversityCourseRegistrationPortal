#ifndef B18_APP_SEAT_TAB_H
#define B18_APP_SEAT_TAB_H

#include "allocation_metrics.h"
#include "portal_process.h"

#include <QWidget>

#include <optional>
#include <unordered_map>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace b18::app { class PerformanceChart; }

namespace b18::seat {

struct Control;

class SeatTab : public QWidget {
    Q_OBJECT
public:
    explicit SeatTab(const QString& fifoDirectory, QWidget* parent = nullptr, app::WorkerGroup* group = nullptr);
    bool workerRunning() const { return process_.pid() > 0; }

signals:
    // Cumulative allocation decisions and jobs waiting for the allocator.
    void allocationProgress(qulonglong processed, qulonglong pending);
    void allocationMeasured(const b18::app::AllocationSample& sample);
    void allocationReceived(const b18::ipc::Frame& frame);
    void workerStopped();

private:
    void receive(const ipc::Frame& frame);
    void showOutcome(const ipc::Message& result);
    void stopped(int status);
    void setRunning(bool running);
    void publishMetrics();
    void updateMetrics(const Control& totals);

    app::WorkerProcess process_;
    app::AllocationSample metrics_{};
    std::optional<app::AllocationSample> queueSample_;
    std::uint64_t snapshotUs_ = 0;
    std::optional<std::uint64_t> previousSnapshotUs_;
    std::uint64_t previousProcessed_ = 0;
    std::unordered_map<std::uint64_t, int> rows_;
    QComboBox* policy_;
    QPushButton* benchmark_;
    QPushButton* refresh_;
    QLabel* pid_;
    QLabel* activity_;
    QLabel* queue_;
    QLabel* deliveries_;
    QLabel* status_;
    QTableWidget* courses_;
    QTableWidget* requests_;
    QTableWidget* waitlist_;
    app::PerformanceChart* chart_;
};

} // namespace b18::seat

#endif
