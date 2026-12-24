#include "clash_tab.h"
#include "dashboard_chart.h"
#include "timetable_clash_checker/control.h"
#include "timetable_clash_checker/timetable.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTime>
#include <QVBoxLayout>
#include <csignal>

namespace b18::clash {
namespace {

QString name(Id id)
{
    const auto index = indexOf(id);
    return index < courses.size() ? QString::fromUtf8(courses[index].name) : QString::number(id);
}

QString timeOfDay(unsigned minutes)
{
    return QTime(minutes / 60, minutes % 60).toString("HH:mm");
}

void append(QTableWidget* table, const QStringList& values)
{
    const int row = table->rowCount();
    table->insertRow(row);
    for (int col = 0; col < values.size(); ++col) {
        table->setItem(row, col, new QTableWidgetItem(values[col]));
    }
}

class Chart : public QWidget {
public:
    explicit Chart(QWidget* parent) : QWidget(parent)
    {
        setObjectName("clashChart");
        setMinimumSize(255, 176);
        setAccessibleName(tr("FIFO and LRU cache hit rates by capacity"));
        QStringList details;
        for (int capacity = 1; capacity <= 6; ++capacity) {
            for (int policy = 0; policy < 2; ++policy) {
                const auto measures = benchmark(static_cast<Policy>(policy), capacity);
                series_[policy].append({static_cast<double>(capacity), measures.rate()});
                details << tr("%1 pages, %2: %3 hits, %4 misses, %5 faults, %6% hit rate")
                    .arg(capacity).arg(policy ? "LRU" : "FIFO").arg(measures.hits).arg(measures.misses)
                    .arg(measures.faults()).arg(measures.rate(), 0, 'f', 1);
            }
        }
        setAccessibleDescription(details.join("\n"));
        setToolTip(accessibleDescription());
    }

    void paintEvent(QPaintEvent*) override
    {
        namespace ui = app::ui;
        QPainter painter(this);
        ui::preparePlot(painter);
        const int next = ui::legend(painter, 5, 13, QStringLiteral("FIFO"), ui::seriesBlue);
        ui::legend(painter, next, 13, QStringLiteral("LRU"), ui::seriesTeal);
        const QRectF plot(43, 27, width() - 62, height() - 69);
        ui::plotAxes(painter, plot, 100, QStringLiteral("%"));
        ui::plotLine(painter, plot, series_[0], 1, 6, 100, ui::seriesBlue, Qt::SolidLine, true);
        ui::plotLine(painter, plot, series_[1], 1, 6, 100, ui::seriesTeal, Qt::DashLine);
        painter.setPen(ui::muted);
        for (int i = 0; i < 6; ++i) {
            painter.drawText(QRectF(plot.left() + i * plot.width() / 5 - 10, plot.bottom() + 4, 20, 16),
                             Qt::AlignCenter, QString::number(i + 1));
        }
        painter.drawText(QRectF(plot.left(), plot.bottom() + 22, plot.width(), 16),
                         Qt::AlignCenter, tr("Cache capacity (pages)"));
    }

private:
    std::array<QVector<QPointF>, 2> series_;

};

} // namespace

ClashTab::ClashTab(const QString& directory, QWidget* parent, app::WorkerGroup* group)
    : QWidget(parent), process_("b18_clash_worker", SIGALRM, [](const ipc::Frame& frame) {
          const auto event = decodeControl(frame);
          return event && event->type == Type::Stats;
      }, directory), stats_(new QLabel(this)), activity_(new QLabel(this)),
      status_(new QLabel(this)), results_(new QTableWidget(this))
{
    namespace ui = app::ui;
    auto* layout = ui::pageLayout(this);
    auto* metrics = new QHBoxLayout;
    metrics->setSpacing(10);
    metrics_[0] = ui::metric(*metrics, this, tr("Requests checked"), ui::Tone::Info);
    metrics_[1] = ui::metric(*metrics, this, tr("Conflicts found"), ui::Tone::Error);
    metrics_[2] = ui::metric(*metrics, this, tr("Cache hits"), ui::Tone::Success);
    metrics_[3] = ui::metric(*metrics, this, tr("Cache faults"), ui::Tone::Warning);
    metrics_[4] = ui::metric(*metrics, this, tr("Cache hit rate"));
    metrics_[4]->setText(QStringLiteral("0%"));
    layout->addLayout(metrics);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(12);
    auto* timetableCard = ui::card(this);
    timetableCard->addWidget(ui::text(tr("Course timetable"), "section", this));
    auto* schedule = new QTableWidget(this);
    ui::table(*schedule, {tr("Day"), tr("Time"), tr("Course")}, 2);
    for (const auto i : {0, 1, 3, 2}) {
        const auto meeting = meetings[i];
        const auto course = name(courses[i].id);
        append(schedule, {meeting.day == 1 ? tr("Monday") : tr("Tuesday"),
                          timeOfDay(meeting.start) + " – " + timeOfDay(meeting.end), course});
        schedule->item(schedule->rowCount() - 1, 2)->setToolTip(course);
    }
    timetableCard->addWidget(schedule, 1);

    auto* controlRow = new QHBoxLayout;
    auto* policy = new QComboBox(this);
    policy->setObjectName("clashPolicy");
    policy->addItems({"FIFO", "LRU"});
    auto* policyLabel = ui::text(tr("Live &cache policy · 3 pages"), "field", this);
    policyLabel->setBuddy(policy);
    controlRow->addWidget(policyLabel, 1);
    controlRow->addWidget(policy);
    timetableCard->addLayout(controlRow);
    top->addWidget(timetableCard->parentWidget(), 3);

    auto* comparison = ui::card(this);
    comparison->addWidget(ui::text(tr("FIFO vs LRU"), "section", this));
    comparison->addWidget(ui::text(tr("Cache hit rate · 24 lookups per policy"), "muted", this));
    comparison->addWidget(new Chart(this), 1);
    top->addWidget(comparison->parentWidget(), 2);
    auto* schedules = new QWidget(this);
    schedules->setLayout(top);
    schedules->setMaximumHeight(345);
    layout->addWidget(schedules, 5);

    auto* history = ui::card(this);
    history->addWidget(ui::text(tr("Validation history"), "section", this));
    results_->setObjectName("clashResults");
    ui::table(*results_, {tr("Request"), tr("Student"), tr("Course"), tr("Validation")}, 3, 3);
    results_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    results_->setColumnWidth(2, 245);
    history->addWidget(results_, 1);
    layout->addWidget(history->parentWidget(), 4);

    auto* worker = ui::card(this);
    worker->setContentsMargins(12, 7, 12, 7);
    auto* workerRow = new QHBoxLayout;
    auto* pid = new QLabel(this);
    pid->setObjectName("clashPid");
    workerRow->addWidget(ui::text(tr("Worker PID"), "field", this));
    workerRow->addWidget(pid);
    workerRow->addSpacing(8);
    workerRow->addWidget(stats_, 1);
    auto* details = new QPushButton(tr("Worker details"), this);
    details->setCheckable(true);
    workerRow->addWidget(details);
    worker->addLayout(workerRow);
    worker->addWidget(activity_);
    worker->addWidget(status_);
    activity_->hide();
    status_->hide();
    connect(details, &QPushButton::toggled, activity_, &QLabel::setVisible);
    connect(details, &QPushButton::toggled, status_, &QLabel::setVisible);
    layout->addWidget(worker->parentWidget());

    connect(policy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int p) {
        process_.submit(encodeControl({Type::SetPolicy, static_cast<std::uint8_t>(p)}));
    });
    connect(&process_, &app::WorkerProcess::frameReceived, this, &ClashTab::receive);
    connect(&process_, &app::WorkerProcess::channelError, status_, &QLabel::setText);
    connect(&process_, &app::WorkerProcess::exited, this, [this, pid, policy](int) {
        pid->setText(tr("Stopped"));
        policy->setEnabled(false);
        activity_->clear();
        status_->show();
        status_->setText(tr("Validation worker stopped. Restart the portal to resume registration."));
        emit workerStopped();
    });
    if (!directory.isEmpty() && process_.start(group, app::WorkerRole::Clash)) {
        pid->setText(QString::number(process_.pid()));
    } else {
        pid->setText(tr("Unavailable"));
        policy->setEnabled(false);
    }
}

void ClashTab::receive(const ipc::Frame& frame)
{
    if (const auto msg = ipc::decode(frame)) {
        QString outcome;
        if (msg->type == ipc::MessageType::ValidationResult) {
            outcome = msg->validation == ipc::ValidationStatus::Clear ? tr("Clear") : tr("Clash with %1").arg(conflict_);
        } else if (msg->type == ipc::MessageType::PromotionValidation) {
            outcome = msg->validation == ipc::ValidationStatus::Clear
                ? tr("Promotion check clear") : tr("Promotion clash with %1").arg(conflict_);
        } else if (msg->type == ipc::MessageType::TimetableRelease) {
            outcome = tr("Registration reservation released");
        }
        if (!outcome.isEmpty()) {
            append(results_, {QString::number(msg->requestId), QString::number(msg->studentId), name(msg->courseId), outcome});
            auto* validation = results_->item(results_->rowCount() - 1, 3);
            validation->setToolTip(outcome);
            const bool overlap = msg->validation == ipc::ValidationStatus::Clash;
            using app::ui::Tone;
            app::ui::status(validation, overlap ? Tone::Error :
                            (msg->validation == ipc::ValidationStatus::Clear ? Tone::Success : Tone::Neutral));
            if (overlap) {
                metrics_[1]->setText(QString::number(++conflicts_));
            }
        }
        if (msg->type == ipc::MessageType::ValidationResult || msg->type == ipc::MessageType::PromotionValidation) {
            conflict_.clear();
        }
        return;
    }
    const auto event = decodeControl(frame);
    if (!event) return;
    switch (event->type) {
    case Type::Stats:
        metrics_[2]->setText(QString::number(event->first));
        metrics_[3]->setText(QString::number(event->third));
        metrics_[4]->setText(tr("%1%").arg(Metrics{event->first, event->second}.rate(), 0, 'f', 1));
        stats_->setText(tr("%1 hits   %2 misses   %3 faults   %4% hit rate")
            .arg(event->first).arg(event->second).arg(event->third)
            .arg(Metrics{event->first, event->second}.rate(), 0, 'f', 1));
        break;
    case Type::Activity:
        metrics_[0]->setText(QString::number(event->first));
        activity_->setText(tr("Receiver listening   ·   Validator %1 (%2 checked, %3 KiB stack)   ·   Seat FIFO %4 (%5 pending)")
            .arg(event->detail & Validating ? tr("busy") : tr("idle")).arg(event->first)
            .arg(event->third / 1024).arg(event->detail & Connected ? tr("connected") : tr("retrying"))
            .arg(event->second));
        break;
    case Type::Conflict:
        conflict_ = name(event->second);
        break;
    case Type::Invalid:
        status_->setText(tr("Ignored an invalid or duplicate request."));
        break;
    case Type::Backlog:
        emit validationProgress(event->first, event->second, event->third);
        break;
    case Type::SetPolicy:
        break;
    }
}

} // namespace b18::clash
