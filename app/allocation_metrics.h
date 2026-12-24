#pragma once

#include <QGroupBox>
#include <QLabel>

#include <chrono>
#include <cstdint>

namespace b18::app {

class LiveMetricsGraph;

struct AllocationSample {
    std::chrono::steady_clock::time_point time;
    std::uint64_t processed = 0;
    std::uint64_t allocated = 0;
    std::uint64_t waitlisted = 0;
    std::uint64_t pending = 0;
    std::uint64_t queue = 0;
    std::uint64_t peakQueue = 0;
    double meanWaitMs = 0;
    double requestsPerSecond = 0;
    bool paused = false;
};

class AllocationMetricsView : public QGroupBox {
public:
    explicit AllocationMetricsView(QWidget* parent = nullptr);
    void addSample(const AllocationSample& sample);

private:
    QLabel* totals_;
    QLabel* workload_;
    LiveMetricsGraph* graph_;
};

} // namespace b18::app
