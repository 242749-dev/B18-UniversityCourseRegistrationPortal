#pragma once

#include "dashboard_style.h"

#include <QPainter>
#include <QPainterPath>
#include <QVector>
#include <cmath>

namespace b18::app::ui {

inline void preparePlot(QPainter& painter)
{
    painter.setRenderHint(QPainter::Antialiasing);
    auto font = painter.font();
    font.setPixelSize(12);
    painter.setFont(font);
    painter.setPen(ink);
}

inline int legend(QPainter& painter, int x, int y, const QString& name, const QColor& color)
{
    painter.setBrush(color);
    painter.setPen(Qt::NoPen);
    painter.drawRoundedRect(QRect(x, y - 8, 12, 7), 2, 2);
    painter.setPen(muted);
    painter.drawText(x + 18, y, name);
    return x + 32 + painter.fontMetrics().horizontalAdvance(name);
}

inline double axisMaximum(double value)
{
    if (value <= 0) {
        return 1;
    }
    const double step = std::pow(10.0, std::floor(std::log10(value)));
    return std::ceil(value / step) * step;
}

inline void plotAxes(QPainter& painter, const QRectF& plot, double maximum, const QString& suffix)
{
    for (int i = 0; i <= 4; ++i) {
        const qreal y = plot.bottom() - i * plot.height() / 4;
        painter.setPen(border);
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        painter.setPen(muted);
        const auto label = QString::number(maximum * i / 4, 'g', 3) + suffix;
        painter.drawText(QRectF(0, y - 8, plot.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter, label);
    }
}

inline void plotLine(QPainter& painter, const QRectF& plot, const QVector<QPointF>& samples,
                     double xStart, double xEnd, double maximum, const QColor& color, Qt::PenStyle style = Qt::SolidLine,
                     bool markers = false)
{
    if (samples.isEmpty()) {
        return;
    }
    const auto coordinate = [&](const QPointF& sample) {
        return QPointF(plot.left() + (sample.x() - xStart) * plot.width() / (xEnd - xStart),
                       plot.bottom() - sample.y() * plot.height() / maximum);
    };
    QPainterPath path;
    path.moveTo(coordinate(samples.front()));
    for (int i = 1; i < samples.size(); ++i) {
        path.lineTo(coordinate(samples[i]));
    }
    painter.save();
    painter.setClipRect(plot.adjusted(-3, -3, 3, 3));
    painter.setPen(QPen(color, 2, style, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    if (markers) {
        for (const auto& sample : samples) {
            painter.drawEllipse(coordinate(sample), 3, 3);
        }
    } else {
        painter.drawEllipse(coordinate(samples.back()), 3, 3);
    }
    painter.restore();
}

class TrendChart : public QWidget {
public:
    TrendChart(QString name, QString units, QColor color, QWidget* parent, bool integerAxis = false)
        : QWidget(parent), name_(std::move(name)), units_(std::move(units)), color_(std::move(color)), integerAxis_(integerAxis)
    {
        setMinimumHeight(145);
        setAccessibleName(name_);
    }

    void clear()
    {
        points_.clear();
        update();
    }

    void add(double elapsedSeconds, double value)
    {
        points_.append({elapsedSeconds, value});
        while (points_.size() > 2 && points_[1].x() < elapsedSeconds - 30) {
            points_.removeFirst();
        }
        setAccessibleDescription(tr("%1 %2 at %3 seconds").arg(value, 0, 'f', 1).arg(units_)
                                 .arg(elapsedSeconds, 0, 'f', 1));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        preparePlot(painter);
        legend(painter, 5, 15, name_ + QStringLiteral(" · ") + units_, color_);
        const QRectF plot(38, 29, width() - 51, height() - 57);
        double high = 0;
        for (const auto& point : points_) {
            high = qMax(high, point.y());
        }
        const double rounded = axisMaximum(high);
        const int increment = rounded >= 20 ? 20 : 4;
        const double maximum = integerAxis_ ? std::ceil(rounded / increment) * increment : rounded;
        const double end = points_.isEmpty() ? 10 : qMax(5.0, std::ceil(points_.back().x() / 5) * 5);
        const double start = qMax(0.0, end - 30);
        plotAxes(painter, plot, maximum, {});
        plotLine(painter, plot, points_, start, end, maximum, color_);
        painter.setPen(muted);
        const int divisions = end - start <= 10 ? 5 : static_cast<int>((end - start) / 5);
        for (int i = 0; i <= divisions; ++i) {
            const double time = start + i * (end - start) / divisions;
            const QRectF tick(plot.left() + i * plot.width() / divisions - 20, plot.bottom() + 4, 40, 18);
            painter.drawText(tick, Qt::AlignCenter, QString::number(time, 'g', 3) + QStringLiteral(" s"));
        }
        if (points_.isEmpty()) {
            painter.drawText(plot, Qt::AlignCenter, tr("Start a surge to collect samples"));
        }
    }

private:
    QString name_, units_;
    QColor color_;
    QVector<QPointF> points_;
    bool integerAxis_;
};

} // namespace b18::app::ui
