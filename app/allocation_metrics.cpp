#include "allocation_metrics.h"

#include "live_metrics_graph.h"

#include <QVBoxLayout>

namespace b18::app {

AllocationMetricsView::AllocationMetricsView(QWidget* parent)
    : QGroupBox(tr("Live allocation metrics · session"), parent),
      totals_(new QLabel(tr("Waiting for allocator metrics"), this)), workload_(new QLabel(this)),
      graph_(new LiveMetricsGraph(tr("Queue · jobs"), this))
{
    auto* layout = new QVBoxLayout(this);
    totals_->setWordWrap(true);
    workload_->setWordWrap(true);
    totals_->setObjectName(QStringLiteral("allocationTotals"));
    workload_->setObjectName(QStringLiteral("allocationWorkload"));
    graph_->setAccessibleName(tr("Allocation throughput and queue, latest 30 seconds"));
    graph_->setObjectName(QStringLiteral("allocationLiveGraph"));
    graph_->setToolTip(tr("Shading marks group pauses. The queue holds its last sampled value while workers are paused."));
    layout->addWidget(totals_);
    layout->addWidget(workload_);
    layout->addWidget(graph_);
}

void AllocationMetricsView::addSample(const AllocationSample& sample)
{
    const auto number = [](std::uint64_t count) { return QString::number(static_cast<qulonglong>(count)); };
    totals_->setText(tr("Processed %1   Allocated %2   Waitlisted %3   Mean queue wait %4 ms")
        .arg(number(sample.processed), number(sample.allocated), number(sample.waitlisted),
             QString::number(sample.meanWaitMs, 'f', 2)));
    workload_->setText(tr("%1 requests/s   Pending %2   Queue %3   Peak queue %4")
        .arg(QString::number(sample.requestsPerSecond, 'f', 1), number(sample.pending),
             number(sample.queue), number(sample.peakQueue))
        + (sample.paused ? tr("   Workers paused") : QString{}));
    graph_->addSample({sample.time, sample.requestsPerSecond, static_cast<double>(sample.queue),
        sample.paused ? LiveMetricsGraph::State::Paused : LiveMetricsGraph::State::Live});
}

} // namespace b18::app
