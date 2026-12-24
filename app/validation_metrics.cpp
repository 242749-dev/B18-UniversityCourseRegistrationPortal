#include "validation_metrics.h"

#include "live_metrics_graph.h"

#include <QLabel>
#include <QVBoxLayout>

namespace b18::app {

ValidationMetricsView::ValidationMetricsView(QWidget* parent)
    : QGroupBox(tr("Live validation metrics · session"), parent),
      totals_(new QLabel(this)), workload_(new QLabel(this)),
      status_(new QLabel(tr("Waiting for validation metrics"), this)),
      graph_(new LiveMetricsGraph(tr("Backlog · jobs"), this))
{
    auto* layout = new QVBoxLayout(this);
    totals_->setObjectName(QStringLiteral("validationTotals"));
    workload_->setObjectName(QStringLiteral("validationWorkload"));
    status_->setObjectName(QStringLiteral("validationStatus"));
    graph_->setObjectName(QStringLiteral("validationLiveGraph"));
    graph_->setAccessibleName(tr("Validation throughput and backlog, latest 30 seconds"));
    graph_->setToolTip(tr("Shading marks group pauses. Gaps mark unavailable worker samples."));
    for (auto* label : {totals_, workload_, status_}) {
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    layout->addWidget(graph_);
}

void ValidationMetricsView::addSample(const ValidationSample& sample)
{
    const auto number = [](std::uint64_t count) { return QString::number(static_cast<qulonglong>(count)); };
    totals_->setText(tr("Successful %1   Rejected conflicts %2   Mean queue wait %3 ms")
        .arg(number(sample.clear), number(sample.clashes), QString::number(sample.meanWaitMs, 'f', 3)));
    const auto rate = sample.state == ValidationState::Live || sample.state == ValidationState::Paused
        ? QString::number(sample.requestsPerSecond, 'f', 1) : QStringLiteral("—");
    workload_->setText(tr("%1 requests/s   Pending %2   Backlog %3   Peak backlog %4")
        .arg(rate, number(sample.pending), number(sample.backlog), number(sample.peakBacklog)));

    auto graphState = LiveMetricsGraph::State::Stale;
    QString status;
    switch (sample.state) {
    case ValidationState::Waiting:
        status = tr("Waiting for validation metrics");
        break;
    case ValidationState::Live:
        graphState = LiveMetricsGraph::State::Live;
        status = tr("Worker metrics live");
        break;
    case ValidationState::Paused:
        graphState = LiveMetricsGraph::State::Paused;
        status = tr("Workers paused · showing last worker totals and backlog");
        break;
    case ValidationState::Stale:
        status = tr("Worker metrics stale · showing last worker totals and backlog");
        break;
    case ValidationState::Stopped:
        status = tr("Worker pipeline stopped · showing last worker totals and backlog");
        break;
    }
    if (sample.recovering) {
        status += tr("   ·   Awaiting first validation after resume");
    } else if (sample.recoveryMs) {
        status += tr("   ·   Last recovery %1 ms").arg(*sample.recoveryMs, 0, 'f', 1);
    }
    status_->setText(status);
    graph_->addSample({sample.time, sample.requestsPerSecond, static_cast<double>(sample.backlog), graphState});
}

} // namespace b18::app
