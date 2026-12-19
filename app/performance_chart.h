#ifndef B18_APP_PERFORMANCE_CHART_H
#define B18_APP_PERFORMANCE_CHART_H

#include <QPainter>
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
        setMinimumHeight(222);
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
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), palette().base());

        if (!samples_[0] || !samples_[1]) {
            painter.setPen(palette().text().color());
            painter.drawText(rect().adjusted(14, 0, -14, 0), Qt::AlignCenter | Qt::TextWordWrap,
                             prompt_);
            return;
        }

        const QColor firstColor("#285f9e");
        const QColor secondColor("#007a68");
        painter.setPen(firstColor);
        painter.drawText(12, 20, policies_[0]);
        painter.setPen(secondColor);
        painter.drawText(24 + painter.fontMetrics().horizontalAdvance(policies_[0]), 20, policies_[1]);

        const std::array<QString, 3> headings{tr("Mean waiting (ms)"), tr("Mean turnaround (ms)"),
                                              tr("Throughput (requests/s)")};
        const auto& first = *samples_[0];
        const auto& second = *samples_[1];
        const int rowHeight = (height() - 34) / 3;
        for (std::size_t metric = 0; metric < headings.size(); ++metric) {
            const int y = 36 + static_cast<int>(metric) * rowHeight;
            painter.setPen(palette().text().color());
            painter.drawText(12, y, headings[metric]);
            const double scale = std::max(1, width() - 85)
                / static_cast<double>(std::max<std::uint64_t>({1, first[metric], second[metric]}));
            const auto drawBar = [&](std::uint64_t value, const QColor& color, int top) {
                const int length = static_cast<int>(value * scale);
                painter.fillRect(QRect(12, top, length, 10), color);
                painter.setPen(palette().text().color());
                painter.drawText(18 + length, top + 10, measured(value));
            };
            drawBar(first[metric], firstColor, y + 6);
            drawBar(second[metric], secondColor, y + 22);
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
