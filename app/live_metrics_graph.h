#pragma once

#include <QPainter>
#include <QPainterPath>
#include <QWidget>

#include <algorithm>
#include <chrono>
#include <deque>

namespace b18::app {

class LiveMetricsGraph : public QWidget {
public:
    explicit LiveMetricsGraph(const QString& backlogTitle, QWidget* parent)
        : QWidget(parent), backlogTitle_(backlogTitle)
    {
        setMinimumHeight(105);
    }

    enum class State { Live, Paused, Stale };

    struct Sample {
        std::chrono::steady_clock::time_point time;
        double rate;
        double backlog;
        State state;
    };

    void addSample(const Sample& sample)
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
                 &Sample::rate);
        drawPlot(painter, panelWidth, width() - panelWidth, backlogTitle_, palette().link().color(),
                 &Sample::backlog);
    }

private:
    void drawPlot(QPainter& painter, int left, int width, const QString& title,
                  const QColor& color, double Sample::* field) const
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
            if (sample.state != State::Stale) {
                maximum = std::max(maximum, sample.*field);
            }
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
        QPointF previous;
        painter.save();
        painter.setClipRect(plot.adjusted(0, -1, 1, 1));
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const auto& sample = samples_[i];
            const auto age = std::chrono::duration<double>(newest - sample.time).count();
            const double x = plot.right() - plot.width() * age / window.count();
            const double y = plot.bottom() - plot.height() * (sample.*field) / maximum;
            const auto previousState = i == 0 ? State::Stale : samples_[i - 1].state;
            if (previousState == State::Paused) {
                painter.fillRect(QRectF(previous.x(), plot.top(), x - previous.x(), plot.height()), pauseColor);
            }
            if (sample.state != State::Stale) {
                if (previousState == State::Stale) {
                    line.moveTo(x, y);
                } else {
                    line.lineTo(x, previous.y());
                    line.lineTo(x, y);
                }
            } else if (previousState != State::Stale) {
                line.lineTo(x, previous.y());
            }
            previous = QPointF(x, y);
        }
        painter.setPen(QPen(color, 2));
        painter.drawPath(line);
        if (samples_.back().state != State::Stale) {
            painter.drawPoint(previous);
        }
        painter.restore();
    }

    static constexpr std::chrono::seconds window{30};
    QString backlogTitle_;
    std::deque<Sample> samples_;
};

} // namespace b18::app
