#pragma once

#include <QGroupBox>

#include <chrono>
#include <cstdint>
#include <optional>

class QLabel;

namespace b18::app {

class LiveMetricsGraph;

enum class ValidationState { Waiting, Live, Paused, Stale, Stopped };

struct ValidationSample {
    std::chrono::steady_clock::time_point time;
    std::uint64_t clear = 0;
    std::uint64_t clashes = 0;
    std::uint64_t pending = 0;
    std::uint64_t backlog = 0;
    std::uint64_t peakBacklog = 0;
    double meanWaitMs = 0;
    double requestsPerSecond = 0;
    ValidationState state = ValidationState::Waiting;
    bool recovering = false;
    std::optional<double> recoveryMs;
};

class ValidationMetricsView : public QGroupBox {
public:
    explicit ValidationMetricsView(QWidget* parent = nullptr);
    void addSample(const ValidationSample& sample);

private:
    QLabel* totals_;
    QLabel* workload_;
    QLabel* status_;
    LiveMetricsGraph* graph_;
};

} // namespace b18::app
