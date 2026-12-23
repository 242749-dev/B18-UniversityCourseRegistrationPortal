#pragma once

#include "worker_group.h"

#include <QElapsedTimer>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <map>
#include <optional>

class QLabel;
class QPushButton;
class QSpinBox;

namespace b18::portal { class PortalTab; }
namespace b18::seat { class SeatTab; }
namespace b18::clash { class ClashTab; }

namespace b18::app {

namespace ui { class TrendChart; }
class PauseComparison;

class RegistrationSurge : public QWidget {
    Q_OBJECT

public:
    struct Timing {
        double elapsedSeconds = 0;
        double activeSeconds = 0;
    };

    RegistrationSurge(portal::PortalTab& portal, seat::SeatTab& seat, clash::ClashTab& clash,
                      WorkerGroup& workers, QWidget* parent = nullptr);
    void finishSubmitting();
    Timing timing() const;

private:
    void generate();
    void updateControls();
    void setPaused(bool paused);
    void updateTiming();
    void sample();
    void finishRun();

    struct Run {
        double seconds;
        double rate;
    };

    using Clock = std::chrono::steady_clock;
    portal::PortalTab& portal_;
    WorkerGroup& workers_;
    QTimer generator_;
    QTimer sampler_;
    QElapsedTimer elapsed_;
    std::map<int, std::array<std::optional<Run>, 2>> comparisons_;
    qint64 lastSampleMs_ = 0;
    int lastResolved_ = 0;
    bool pausedRun_ = false;
    QSet<qulonglong> pending_;
    std::uint64_t nextStudent_ = std::uint64_t{1} << 63;
    int requested_ = 0;
    int submitted_ = 0;
    int resolved_ = 0;
    int interrupted_ = 0;
    bool closing_ = false;
    std::optional<Clock::time_point> startedAt_;
    std::optional<Clock::time_point> finishedAt_;
    std::optional<Clock::time_point> pausedAt_;
    Clock::duration pausedTime_{};

    QSpinBox* count_;
    QPushButton* start_;
    QPushButton* pause_;
    QPushButton* resume_;
    QPushButton* stop_;
    QLabel* progress_;
    QLabel* timing_;
    QLabel* groupStatus_;
    QLabel* message_;
    std::array<QLabel*, 3> workerStatus_;
    std::array<QLabel*, 3> workerPids_{};
    std::array<QLabel*, 5> metrics_{};
    ui::TrendChart* throughput_;
    ui::TrendChart* backlog_;
    PauseComparison* comparison_;
    QLabel* comparisonGuide_;
};

} // namespace b18::app
