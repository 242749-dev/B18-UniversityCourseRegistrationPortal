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

constexpr auto staleAfter = std::chrono::milliseconds(750);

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
        auto* item = new QTableWidgetItem(values[col]);
        item->setToolTip(values[col]);
        table->setItem(row, col, item);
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
      }, directory), group_(group), stats_(new QLabel(this)), activity_(new QLabel(this)),
      status_(new QLabel(this)), results_(new QTableWidget(this))
{
    namespace ui = app::ui;
    auto* layout = ui::pageLayout(this);
    auto* metrics = new QHBoxLayout;
    metrics->setSpacing(10);
    metricCards_[0] = ui::metric(*metrics, this, tr("Requests checked"), ui::Tone::Info);
    metricCards_[1] = ui::metric(*metrics, this, tr("Conflicts found"), ui::Tone::Error);
    metricCards_[2] = ui::metric(*metrics, this, tr("Cache hits"), ui::Tone::Success);
    metricCards_[3] = ui::metric(*metrics, this, tr("Cache faults"), ui::Tone::Warning);
    metricCards_[4] = ui::metric(*metrics, this, tr("Cache hit rate"));
    metricCards_[4]->setText(QStringLiteral("0%"));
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

    auto* metricsView = new app::ValidationMetricsView(this);
    connect(this, &ClashTab::validationMeasured, metricsView, &app::ValidationMetricsView::addSample);
    auto* metricsToggle = new QPushButton(tr("Live metrics"), this);
    metricsToggle->setCheckable(true);
    workerRow->addWidget(metricsToggle);
    connect(metricsToggle, &QPushButton::toggled, metricsView, &QWidget::setVisible);
    metricsView->hide();
    layout->addWidget(metricsView);

    connect(policy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int p) {
        process_.submit(encodeControl({Type::SetPolicy, static_cast<std::uint8_t>(p)}));
    });
    connect(&process_, &app::WorkerProcess::frameReceived, this, &ClashTab::receive);
    connect(&process_, &app::WorkerProcess::channelError, this, [this](const QString& error) {
        status_->setText(error);
        stopped_ = true;
        publishMetrics(Clock::now());
    });
    connect(&process_, &app::WorkerProcess::exited, this, [this, pid, policy](int) {
        pid->setText(tr("Stopped"));
        policy->setEnabled(false);
        activity_->clear();
        status_->show();
        status_->setText(tr("Validation worker stopped. Restart the portal to resume registration."));
        stopped_ = true;
        emit workerStopped();
        publishMetrics(Clock::now());
    });
    if (!directory.isEmpty() && process_.start(group, app::WorkerRole::Clash)) {
        pid->setText(QString::number(process_.pid()));
    } else {
        stopped_ = true;
        pid->setText(tr("Unavailable"));
        policy->setEnabled(false);
    }
    if (group_) {
        connect(group_, &app::WorkerGroup::changed, this, &ClashTab::updateWorkerState);
    }
    connect(&metricsTimer_, &QTimer::timeout, this, [this] { publishMetrics(Clock::now()); });
    metricsTimer_.start(200);
}

ClashTab::~ClashTab()
{
    if (group_) {
        disconnect(group_, nullptr, this, nullptr);
    }
}

void ClashTab::updateWorkerState()
{
    const bool wasStopped = stopped_;
    const bool wasPaused = paused_;
    stopped_ |= std::any_of(group_->members().begin(), group_->members().end(), [](const auto& member) {
        return member.state == app::WorkerState::Exited;
    });
    paused_ = group_->paused();
    if (wasPaused && !paused_ && !stopped_) {
        resumedAt_ = group_->resumedAt();
        metrics_.recovering = !pending_.empty();
        if (metrics_.recovering) {
            metrics_.recoveryMs.reset();
        }
    }
    if (paused_ || stopped_) {
        metrics_.recovering = false;
    }
    if (paused_ != wasPaused || stopped_ != wasStopped) {
        publishMetrics(Clock::now());
    }
}

void ClashTab::readSnapshot(const Control& snapshot)
{
    const Clock::time_point workerAt{std::chrono::nanoseconds(snapshot.first)};
    if (paused_ || stopped_ || workerAt < resumedAt_) {
        return;
    }

    const auto now = Clock::now();
    const auto checked = sampledClear_ + sampledClashes_;
    rate_ = 0;
    if (snapshotAt_ && *snapshotAt_ >= resumedAt_ && workerAt > *snapshotAt_
        && workerAt - *snapshotAt_ <= staleAfter) {
        rate_ = (checked - metrics_.clear - metrics_.clashes)
            / std::chrono::duration<double>(workerAt - *snapshotAt_).count();
    }
    snapshotAt_ = workerAt;
    metrics_.clear = sampledClear_;
    metrics_.clashes = sampledClashes_;
    metrics_.backlog = sampledBacklog_;
    metrics_.peakBacklog = snapshot.third;
    metrics_.meanWaitMs = checked ? sampledWaitNs_ / (checked * 1e6) : 0;

    // A buffered snapshot can arrive after SIGCONT. Only a check timestamped
    // after resume proves that the validator made forward progress.
    if (metrics_.recovering) {
        const Clock::time_point lastChecked{std::chrono::nanoseconds(snapshot.second)};
        if (lastChecked >= resumedAt_) {
            metrics_.recoveryMs = std::chrono::duration<double, std::milli>(now - resumedAt_).count();
            metrics_.recovering = false;
        } else if (pending_.empty()) {
            metrics_.recovering = false;
        }
    }
    publishMetrics(now);
}

void ClashTab::publishMetrics(Clock::time_point now)
{
    auto state = app::ValidationState::Waiting;
    if (stopped_) {
        state = app::ValidationState::Stopped;
    } else if (paused_) {
        state = app::ValidationState::Paused;
    } else if (snapshotAt_) {
        state = *snapshotAt_ < resumedAt_ || now - *snapshotAt_ > staleAfter
            ? app::ValidationState::Stale : app::ValidationState::Live;
    }
    metrics_.time = now;
    metrics_.pending = pending_.size();
    metrics_.state = state;
    metrics_.requestsPerSecond = state == app::ValidationState::Live ? rate_ : 0;
    emit validationMeasured(metrics_);
}

void ClashTab::receive(const ipc::Frame& frame)
{
    if (const auto msg = ipc::decode(frame)) {
        QString outcome;
        if (msg->type == ipc::MessageType::ValidationResult) {
            pending_.erase(msg->requestId);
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
                metricCards_[1]->setText(QString::number(++conflicts_));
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
        metricCards_[2]->setText(QString::number(event->first));
        metricCards_[3]->setText(QString::number(event->third));
        metricCards_[4]->setText(tr("%1%").arg(Metrics{event->first, event->second}.rate(), 0, 'f', 1));
        stats_->setText(tr("%1 hits   %2 misses   %3 faults   %4% hit rate")
            .arg(event->first).arg(event->second).arg(event->third)
            .arg(Metrics{event->first, event->second}.rate(), 0, 'f', 1));
        break;
    case Type::Activity:
        metricCards_[0]->setText(QString::number(event->first));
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
        sampledBacklog_ = event->second;
        emit validationProgress(event->first, event->second, event->third);
        break;
    case Type::ValidationTotals:
        sampledClear_ = event->first;
        sampledClashes_ = event->second;
        sampledWaitNs_ = event->third;
        break;
    case Type::ValidationSnapshot:
        readSnapshot(*event);
        break;
    case Type::SetPolicy:
        break;
    }
}

} // namespace b18::clash
