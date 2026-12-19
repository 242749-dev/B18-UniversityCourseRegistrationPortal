#ifndef B18_APP_PORTAL_TAB_H
#define B18_APP_PORTAL_TAB_H

#include "portal_process.h"

#include <QWidget>

#include <array>
#include <unordered_map>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace b18::app { class PerformanceChart; }

namespace b18::portal {

class PortalTab : public QWidget {
    Q_OBJECT
public:
    explicit PortalTab(QWidget* parent = nullptr, app::WorkerGroup* group = nullptr);
    QString fifoDirectory() const { return process_.pid() > 0 ? process_.fifoDirectory() : QString{}; }
    void registrationUnavailable();
    bool canRegister() const { return workerReady_ && registrationAvailable_ && !closing_; }
    int pendingRegistrations() const { return totals_[0] + totals_[1] + totals_[2]; }
    std::uint64_t submitRegistration(std::uint64_t studentId, std::uint64_t courseId);
    void finishSubmitting();

signals:
    void registrationAvailabilityChanged();
    void registrationSubmitted(qulonglong requestId);
    void registrationFinished(qulonglong requestId, bool interrupted);
    void allocationReceived(const b18::ipc::Frame& frame);

private:
    enum class RequestState { Queued, PendingIntegration, AwaitingAllocation, Completed, Rejected, Waiting, Interrupted };

    void submit(int count);
    void receive(const ipc::Frame& frame);
    void stopped(int status);
    void interruptPending();
    void setRunning(bool running);
    void log(const QString& message);
    void setStatus(std::uint64_t requestId, RequestState state);
    void updateCounts();

    PortalProcess process_;
    std::unordered_map<std::uint64_t, int> rows_;
    std::array<int, 7> totals_{};
    std::uint64_t nextRequest_ = 1;
    qint64 workerPid_ = -1;
    bool workerReady_ = false;
    bool registrationAvailable_ = true;
    bool closing_ = false;

    QLineEdit* student_;
    QComboBox* course_;
    QComboBox* policy_;
    QSpinBox* batchSize_;
    QPushButton* register_;
    QPushButton* batch_;
    QPushButton* compare_;
    QPushButton* refresh_;
    QLabel* pid_;
    QLabel* queue_;
    QLabel* activity_;
    QLabel* counts_;
    QTableWidget* requests_;
    QPlainTextEdit* log_;
    app::PerformanceChart* chart_;
};

} // namespace b18::portal

#endif
