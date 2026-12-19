#include "clash_tab.h"
#include "timetable_clash_checker/control.h"
#include "timetable_clash_checker/timetable.h"

#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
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
        setMinimumSize(380, 260);
        QStringList details;
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            for (int p = 0; p < 2; ++p) {
                auto& m = samples_[i][p];
                m = benchmark(static_cast<Policy>(p), i + 1);
                details << tr("%1 pages, %2: %3 hits, %4 misses, %5 faults, %6% hit rate")
                    .arg(i + 1).arg(p ? "LRU" : "FIFO").arg(m.hits).arg(m.misses)
                    .arg(m.faults()).arg(m.rate(), 0, 'f', 1);
            }
        }
        setAccessibleDescription(details.join("\n"));
        setToolTip(accessibleDescription());
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().base());
        const QColor colors[]{QColor("#2865ab"), QColor("#00816e")};
        painter.setPen(palette().text().color());
        painter.drawText(12, 21, tr("Hit rate by capacity · 24 identical lookups"));
        const int step = (height() - 34) / samples_.size();
        for (int i = 0; i < static_cast<int>(samples_.size()); ++i) {
            for (int p = 0; p < 2; ++p) {
                const auto rate = samples_[i][p].rate();
                const int y = 34 + i * step + p * step / 2;
                painter.drawText(12, y + 12, tr("%1  %2").arg(i + 1).arg(p ? "LRU" : "FIFO"));
                painter.fillRect(85, y, (width() - 165) * rate / 100, 12, colors[p]);
                painter.drawText(width() - 68, y + 12, QString::number(rate, 'f', 1) + "%");
            }
        }
    }

private:
    std::array<std::array<Metrics, 2>, 6> samples_{};
};

} // namespace

ClashTab::ClashTab(const QString& directory, QWidget* parent, app::WorkerGroup* group)
    : QWidget(parent), process_("b18_clash_worker", SIGALRM, [](const ipc::Frame& frame) {
          const auto event = decodeControl(frame);
          return event && event->type == Type::Stats;
      }, directory), group_(group), stats_(new QLabel(this)), activity_(new QLabel(this)),
      status_(new QLabel(this)), results_(new QTableWidget(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);

    auto* heading = new QLabel(tr("Timetable validation"), this);
    QFont title = heading->font();
    title.setPointSize(title.pointSize() + 7);
    title.setBold(true);
    heading->setFont(title);
    layout->addWidget(heading);

    auto* live = new QGroupBox(tr("Worker status"), this);
    auto* worker = new QGridLayout(live);
    auto* pid = new QLabel(this);
    pid->setObjectName("clashPid");
    worker->addWidget(new QLabel(tr("Process PID"), live), 0, 0);
    worker->addWidget(pid, 1, 0);
    worker->addWidget(new QLabel(tr("Thread activity"), live), 0, 1);
    worker->addWidget(activity_, 1, 1);
    worker->setColumnStretch(1, 1);
    layout->addWidget(live);

    auto* controls = new QHBoxLayout;
    auto* policy = new QComboBox(this);
    policy->setObjectName("clashPolicy");
    policy->addItems({"FIFO", "LRU"});
    auto* policyLabel = new QLabel(tr("Live &cache policy (3 pages)"), this);
    policyLabel->setBuddy(policy);
    controls->addWidget(policyLabel);
    controls->addWidget(policy);
    controls->addStretch();
    controls->addWidget(stats_);
    layout->addLayout(controls);

    auto* metricsView = new app::ValidationMetricsView(this);
    connect(this, &ClashTab::validationMeasured, metricsView, &app::ValidationMetricsView::addSample);
    auto* charts = new QHBoxLayout;
    charts->addWidget(metricsView, 3);
    charts->addWidget(new Chart(this), 2);
    layout->addLayout(charts);

    auto* schedule = new QTableWidget(this);
    for (auto* table : {schedule, results_}) {
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setAlternatingRowColors(true);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    }
    schedule->setColumnCount(3);
    schedule->setHorizontalHeaderLabels({tr("Course"), tr("Day"), tr("Time")});
    schedule->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (std::size_t i = 0; i < meetings.size(); ++i) {
        const auto m = meetings[i];
        append(schedule, {name(courses[i].id), m.day == 1 ? tr("Monday") : tr("Tuesday"),
                          timeOfDay(m.start) + " – " + timeOfDay(m.end)});
    }
    results_->setObjectName("clashResults");
    results_->horizontalHeader()->setResizeContentsPrecision(24);
    results_->setColumnCount(4);
    results_->setHorizontalHeaderLabels({tr("Request"), tr("Student"), tr("Course"), tr("Validation")});
    results_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    results_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    results_->horizontalHeader()->resizeSection(3, 155);
    auto* timetable = new QVBoxLayout;
    timetable->addWidget(new QLabel(tr("Course timetable"), this));
    timetable->addWidget(schedule, 1);
    auto* history = new QVBoxLayout;
    history->addWidget(new QLabel(tr("Validation history"), this));
    history->addWidget(results_, 1);
    auto* tables = new QHBoxLayout;
    tables->addLayout(timetable, 2);
    tables->addLayout(history, 3);
    layout->addLayout(tables, 1);
    layout->addWidget(status_);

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
    if (auto msg = ipc::decode(frame); msg && msg->type == ipc::MessageType::ValidationResult) {
        pending_.erase(msg->requestId);
        append(results_, {QString::number(msg->requestId), QString::number(msg->studentId),
                          name(msg->courseId), msg->validation == ipc::ValidationStatus::Clear
                              ? tr("Clear") : tr("Clash with %1").arg(conflict_)});
        conflict_.clear();
        return;
    }
    const auto event = decodeControl(frame);
    if (!event) return;
    switch (event->type) {
    case Type::Stats:
        stats_->setText(tr("%1 hits   %2 misses   %3 faults   %4% hit rate")
            .arg(event->first).arg(event->second).arg(event->third)
            .arg(Metrics{event->first, event->second}.rate(), 0, 'f', 1));
        break;
    case Type::Activity:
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
