#pragma once

#include "portal_process.h"
#include <QWidget>

class QLabel;
class QTableWidget;

namespace b18::clash {

class ClashTab : public QWidget {
    Q_OBJECT
public:
    explicit ClashTab(const QString& directory, QWidget* parent = nullptr, app::WorkerGroup* group = nullptr);
    bool workerRunning() const { return process_.pid() > 0; }
    void settle(const ipc::Frame& result) { process_.submit(result); }

signals:
    // Cumulative checks, queued checks, and validations awaiting FIFO delivery.
    void validationProgress(qulonglong checked, qulonglong pendingValidation, qulonglong pendingDelivery);
    void workerStopped();

private:
    void receive(const ipc::Frame& frame);

    app::WorkerProcess process_;
    QLabel *stats_, *activity_, *status_;
    std::array<QLabel*, 5> metrics_{};
    qulonglong conflicts_ = 0;
    QTableWidget* results_;
    QString conflict_;
};

} // namespace b18::clash
