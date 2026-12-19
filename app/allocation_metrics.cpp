#include "allocation_metrics.h"

#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include <algorithm>
#include <deque>

namespace b18::app {

class AllocationMetricsView::Graph : public QWidget {
public:
    explicit Graph(QWidget* parent) : QWidget(parent)
    {
        setMinimumHeight(105);
        setAccessibleName(tr("Allocation throughput and queue, latest 30 seconds"));
    }

    void addSample(const AllocationSample& sample)
    {
        samples_.push_back(sample);
        const auto cutoff = sample.time - window;
        while (samples_.size() > 1 && samples_[1].time <= cutoff) {
            samples_.pop_front();
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), palette().base());
        const auto panelWidth = width() / 2;
        drawPlot(painter, 0, panelWidth, tr("Throughput · requests/s"), palette().highlight().color(),
                 &AllocationSample::requestsPerSecond);
        drawPlot(painter, panelWidth, width() - panelWidth, tr("Queue · jobs"), palette().link().color(),
                 &AllocationSample::queue);
    }

private:
    template<class Value>
    void drawPlot(QPainter& painter, int left, int width, const QString& title,
                  const QColor& color, Value AllocationSample::* field) const
    {
        const QRectF plot(left + 45, 25, std::max(1, width - 55), height() - 46);
        const auto ink = palette().text().color();
        painter.setPen(ink);
        painter.drawText(left + 8, 17, title);
        painter.drawText(plot.left(), height() - 4, tr("−30 s"));
        painter.drawText(QRectF(plot.left(), height() - 18, plot.width(), 18),
                         Qt::AlignRight | Qt::AlignVCenter, tr("Now"));
        double maximum = 1;
        for (const auto& sample : samples_) {
            maximum = std::max(maximum, static_cast<double>(sample.*field));
        }
        painter.drawText(QRectF(left, plot.top() - 7, 40, 18), Qt::AlignRight,
                         QString::number(maximum, 'f', 0));
        painter.drawText(QRectF(left, plot.bottom() - 11, 40, 18), Qt::AlignRight, QStringLiteral("0"));
        painter.setPen(palette().mid().color());
        painter.drawLine(plot.bottomLeft(), plot.topLeft());
        painter.drawLine(plot.bottomLeft(), plot.bottomRight());
        if (samples_.empty()) {
            return;
        }

        const auto newest = samples_.back().time;
        auto pauseColor = palette().highlight().color();
        pauseColor.setAlpha(38);
        QPainterPath line;
        painter.save();
        painter.setClipRect(plot.adjusted(0, -1, 1, 1));
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const auto& sample = samples_[i];
            const auto age = std::chrono::duration<double>(newest - sample.time).count();
            const double x = plot.right() - plot.width() * age / window.count();
            const double y = plot.bottom() - plot.height() * (sample.*field) / maximum;
            if (i == 0) {
                line.moveTo(x, y);
            } else {
                if (samples_[i - 1].paused) {
                    const double previousX = line.currentPosition().x();
                    painter.fillRect(QRectF(previousX, plot.top(), x - previousX, plot.height()), pauseColor);
                }
                line.lineTo(x, line.currentPosition().y());
                line.lineTo(x, y);
            }
        }
        painter.setPen(QPen(color, 2));
        painter.drawPath(line);
        painter.drawPoint(line.currentPosition());
        painter.restore();
    }

    static constexpr std::chrono::seconds window{30};
    std::deque<AllocationSample> samples_;
};

AllocationMetricsView::AllocationMetricsView(QWidget* parent)
    : QGroupBox(tr("Live allocation metrics · session"), parent),
      totals_(new QLabel(tr("Waiting for allocator metrics"), this)), workload_(new QLabel(this)),
      graph_(new Graph(this))
{
    auto* layout = new QVBoxLayout(this);
    totals_->setWordWrap(true);
    workload_->setWordWrap(true);
    totals_->setObjectName(QStringLiteral("allocationTotals"));
    workload_->setObjectName(QStringLiteral("allocationWorkload"));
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
    graph_->addSample(sample);
}

} // namespace b18::app
