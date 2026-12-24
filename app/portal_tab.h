#ifndef B18_APP_PORTAL_TAB_H
#define B18_APP_PORTAL_TAB_H

#include "portal_process.h"

#include <QWidget>

#include <array>
#include <functional>
#include <unordered_map>
#include <unordered_set>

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
    bool hasPendingRemovals() const { return !pendingRemovals_.empty(); }
    std::uint64_t submitRegistration(std::uint64_t studentId, std::uint64_t courseId);
    void setRemovalHandler(std::function<bool(const ipc::Frame&)> handler);
    void updateWaitlistPosition(qulonglong requestId, qulonglong position);
    void finishSubmitting();

signals:
    void registrationAvailabilityChanged();
    void registrationSubmitted(qulonglong requestId);
    void registrationFinished(qulonglong requestId, bool interrupted);
    void allocationReceived(const b18::ipc::Frame& frame);
    void timetableFeedback(const b18::ipc::Frame& frame);
    void removalFinished();

private:
    enum class RequestState {
        Queued, PendingIntegration, AwaitingAllocation, Completed, Rejected, Waiting, Interrupted,
        Cancelled, LeftWaitlist
    };

    void submit(int count);
    void receive(const ipc::Frame& frame);
    void stopped(int status);
    void interruptPending();
    void setRunning(bool running);
    void log(const QString& message);
    void setStatus(std::uint64_t requestId, RequestState state, bool update = false);
    void updateCounts();
    void updateRemovalButtons();
    void removeSelected(ipc::AllocationStatus status);
    void receiveUpdate(const ipc::Message& result);

    PortalProcess process_;
    std::unordered_map<std::uint64_t, int> rows_;
    std::array<int, 9> totals_{};
    std::function<bool(const ipc::Frame&)> submitRemoval_;
    std::unordered_set<std::uint64_t> pendingRemovals_;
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
    QPushButton* cancel_;
    QPushButton* leave_;
    QPushButton* compare_;
    QPushButton* refresh_;
    QLabel* pid_;
    QLabel* queue_;
    QLabel* activity_;
    std::array<QLabel*, 6> countCards_{};
    QLabel* counts_;
    QTableWidget* requests_;
    QPlainTextEdit* log_;
    app::PerformanceChart* chart_;
};

} // namespace b18::portal

#endif
