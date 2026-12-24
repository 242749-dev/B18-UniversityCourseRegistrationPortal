#pragma once

#include "portal_process.h"
#include "validation_metrics.h"
#include <QWidget>

#include <unordered_set>

class QLabel;
class QTableWidget;

namespace b18::clash {

struct Control;

class ClashTab : public QWidget {
    Q_OBJECT
public:
    explicit ClashTab(const QString& directory, QWidget* parent = nullptr, app::WorkerGroup* group = nullptr);
    ~ClashTab() override;
    bool workerRunning() const { return process_.pid() > 0; }
    void settle(const ipc::Frame& result) { process_.submit(result); }
    void validationSubmitted(qulonglong requestId) { pending_.insert(requestId); }
    void validationInterrupted(qulonglong requestId) { pending_.erase(requestId); }

signals:
    // Cumulative checks, queued checks, and validations awaiting FIFO delivery.
    void validationProgress(qulonglong checked, qulonglong pendingValidation, qulonglong pendingDelivery);
    void validationMeasured(const b18::app::ValidationSample& sample);
    void workerStopped();

private:
    using Clock = std::chrono::steady_clock;
    void receive(const ipc::Frame& frame);
    void updateWorkerState();
    void readSnapshot(const Control& snapshot);
    void publishMetrics(Clock::time_point now);

    app::WorkerProcess process_;
    app::WorkerGroup* group_;
    QTimer metricsTimer_;
    app::ValidationSample metrics_;
    std::unordered_set<qulonglong> pending_;
    std::optional<Clock::time_point> snapshotAt_;
    Clock::time_point resumedAt_{};
    std::uint64_t sampledBacklog_ = 0;
    std::uint64_t sampledClear_ = 0, sampledClashes_ = 0, sampledWaitNs_ = 0;
    double rate_ = 0;
    bool paused_ = false;
    bool stopped_ = false;
    QLabel *stats_, *activity_, *status_;
    std::array<QLabel*, 5> metricLabels_{};
    qulonglong conflicts_ = 0;
    QTableWidget* results_;
    QString conflict_;
};

} // namespace b18::clash
