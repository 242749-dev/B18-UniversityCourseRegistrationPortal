#ifndef B18_APP_PERFORMANCE_CHART_H
#define B18_APP_PERFORMANCE_CHART_H

#include "dashboard_chart.h"
#include <QWidget>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>

namespace b18::app {

class PerformanceChart : public QWidget {
public:
    using Sample = std::array<std::uint64_t, 3>;

    PerformanceChart(std::array<QString, 2> policies, QString prompt, QWidget* parent)
        : QWidget(parent), policies_(std::move(policies)), prompt_(std::move(prompt))
    {
        setMinimumHeight(235);
        setMinimumWidth(250);
    }

    void clear()
    {
        samples_ = {};
        setAccessibleDescription({});
        update();
    }

    void add(std::size_t policy, Sample metrics)
    {
        samples_[policy] = metrics;
        if (samples_[0] && samples_[1]) {
            setAccessibleDescription(tr("%1: %2 ms mean wait, %3 ms mean turnaround, %4 requests/s. "
                                        "%5: %6 ms mean wait, %7 ms mean turnaround, %8 requests/s.")
                .arg(policies_[0], measured((*samples_[0])[0]), measured((*samples_[0])[1]),
                     measured((*samples_[0])[2]), policies_[1], measured((*samples_[1])[0]),
                     measured((*samples_[1])[1]), measured((*samples_[1])[2])));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ui::preparePlot(painter);
        const auto next = ui::legend(painter, 3, 15, policies_[0], ui::seriesBlue);
        ui::legend(painter, next, 15, policies_[1], ui::seriesTeal);

        const std::array<QString, 3> headings{tr("Mean wait (ms)"), tr("Mean turnaround (ms)"),
                                              tr("Throughput (requests/s)")};
        const bool ready = samples_[0] && samples_[1];
        if (!ready) {
            painter.setPen(ui::muted);
            painter.drawText(rect().adjusted(10, 24, -10, 0), Qt::AlignCenter | Qt::TextWordWrap, prompt_);
            return;
        }

        const int rowHeight = qMin(120, (height() - 25) / 3);
        for (std::size_t metric = 0; metric < headings.size(); ++metric) {
            const double first = (*samples_[0])[metric] / 1000.0;
            const double second = (*samples_[1])[metric] / 1000.0;
            const double ceiling = ui::axisMaximum(qMax(first, second));
            const int top = 25 + static_cast<int>(metric) * rowHeight;
            const int span = width() - 62;
            painter.setPen(ui::ink);
            painter.drawText(3, top + 11, headings[metric]);
            for (int tick = 0; tick <= 4; ++tick) {
                const int x = 3 + span * tick / 4;
                painter.setPen(ui::border);
                painter.drawLine(x, top + 18, x, top + 44);
            }
            const auto bar = [&](double value, int y, const QColor& color) {
                const int length = static_cast<int>(span * value / ceiling);
                painter.setPen(Qt::NoPen);
                painter.setBrush(color);
                painter.drawRoundedRect(QRect(3, y, length, 8), 3, 3);
                painter.setPen(ui::ink);
                painter.drawText(length + 8, y + 8, QString::number(value, 'f', 2));
            };
            bar(first, top + 20, ui::seriesBlue);
            bar(second, top + 34, ui::seriesTeal);
            painter.setPen(ui::muted);
            painter.drawText(3, top + 58, QStringLiteral("0"));
            const auto bound = QString::number(ceiling, 'g', 3);
            painter.drawText(3 + span - painter.fontMetrics().horizontalAdvance(bound), top + 58, bound);
        }
    }

private:
    static QString measured(std::uint64_t value) { return QString::number(value / 1000.0, 'f', 2); }

    std::array<QString, 2> policies_;
    QString prompt_;
    std::array<std::optional<Sample>, 2> samples_{};
};

} // namespace b18::app

#endif
