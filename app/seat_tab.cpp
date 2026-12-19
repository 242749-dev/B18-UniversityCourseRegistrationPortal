#include "seat_tab.h"

#include "performance_chart.h"
#include "seat_allocator/control.h"
#include "seat_allocator/scheduling.h"

#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <csignal>
#include <sys/wait.h>

namespace b18::seat {
namespace {

QString amount(std::uint64_t value)
{
    return QString::number(static_cast<qulonglong>(value));
}

void configureTable(QTableWidget& table, const QStringList& labels, int stretchColumn)
{
    table.setColumnCount(labels.size());
    table.setHorizontalHeaderLabels(labels);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);
    table.setAlternatingRowColors(true);
    table.verticalHeader()->hide();
    table.horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table.horizontalHeader()->setResizeContentsPrecision(24);
    table.horizontalHeader()->setSectionResizeMode(stretchColumn, QHeaderView::Stretch);
}

void appendRow(QTableWidget& table, const QStringList& values)
{
    const int row = table.rowCount();
    table.insertRow(row);
    for (int column = 0; column < values.size(); ++column) {
        table.setItem(row, column, new QTableWidgetItem(values[column]));
    }
}

QString courseName(std::uint64_t id)
{
    const auto index = courseIndex(id);
    return index == courses.size() ? amount(id) : QString::fromUtf8(courses[index].name);
}

} // namespace

SeatTab::SeatTab(const QString& fifoDirectory, QWidget* parent, app::WorkerGroup* group)
    : QWidget(parent), process_(QStringLiteral("b18_seat_worker"), SIGUSR2, [](const ipc::Frame& frame) {
          const auto event = decodeControl(frame);
          return event && event->type == ControlType::Stats;
      }, fifoDirectory), policy_(new QComboBox(this)), benchmark_(new QPushButton(tr("Run benchmark"), this)),
      refresh_(new QPushButton(tr("Refresh stats"), this)), pid_(new QLabel(tr("Starting"), this)),
      activity_(new QLabel(QStringLiteral("—"), this)), queue_(new QLabel(QStringLiteral("—"), this)),
      deliveries_(new QLabel(QStringLiteral("—"), this)),
      status_(new QLabel(tr("Waiting for timetable validations"), this)),
      courses_(new QTableWidget(this)), requests_(new QTableWidget(this)), waitlist_(new QTableWidget(this)),
      chart_(new app::PerformanceChart({tr("Priority"), tr("Round Robin")},
          tr("Run the benchmark to compare both policies on the same 12 requests."), this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);

    auto* heading = new QLabel(tr("Seat allocation"), this);
    QFont title = heading->font();
    title.setPointSize(title.pointSize() + 7);
    title.setBold(true);
    heading->setFont(title);
    layout->addWidget(heading);

    auto* live = new QGroupBox(tr("Worker status"), this);
    auto* worker = new QGridLayout(live);
    worker->addWidget(new QLabel(tr("Process PID"), live), 0, 0);
    worker->addWidget(pid_, 1, 0);
    worker->addWidget(new QLabel(tr("Allocation queue"), live), 0, 1);
    worker->addWidget(queue_, 1, 1);
    worker->addWidget(new QLabel(tr("FIFO delivery"), live), 0, 2);
    worker->addWidget(deliveries_, 1, 2);
    worker->addWidget(new QLabel(tr("Thread activity"), live), 0, 3);
    worker->addWidget(activity_, 1, 3);
    worker->addWidget(refresh_, 1, 4);
    worker->setColumnStretch(3, 1);
    layout->addWidget(live);

    auto* toolbar = new QHBoxLayout;
    auto* policyLabel = new QLabel(tr("Scheduling &policy"), this);
    policyLabel->setBuddy(policy_);
    policy_->addItem(tr("Priority (course priority)"));
    policy_->addItem(tr("Round Robin (%1 ms quantum)").arg(quantum.count()));
    toolbar->addWidget(policyLabel);
    toolbar->addWidget(policy_);
    toolbar->addWidget(status_, 1);
    layout->addLayout(toolbar);

    configureTable(*courses_, {tr("Course"), tr("Total"), tr("Occupied"), tr("Available"), tr("Waitlisted")}, 0);
    for (std::size_t index = 0; index < courses.size(); ++index) {
        appendRow(*courses_, {courseName(courses[index].id), amount(rules[index].capacity), QStringLiteral("0"),
                              amount(rules[index].capacity), QStringLiteral("0")});
    }
    courses_->setFixedHeight(courses_->horizontalHeader()->sizeHint().height()
                             + courses_->verticalHeader()->defaultSectionSize() * courses_->rowCount()
                             + courses_->frameWidth() * 2 + 2);
    configureTable(*requests_, {tr("Request"), tr("Student"), tr("Course"), tr("Outcome")}, 3);
    configureTable(*waitlist_, {tr("Student"), tr("Course"), tr("Position")}, 1);
    requests_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);

    auto* left = new QWidget(this);
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    auto* metricsView = new app::AllocationMetricsView(left);
    leftLayout->addWidget(metricsView);
    connect(this, &SeatTab::allocationMeasured, metricsView, &app::AllocationMetricsView::addSample);
    leftLayout->addWidget(new QLabel(tr("Course capacity"), left));
    leftLayout->addWidget(courses_);
    leftLayout->addWidget(new QLabel(tr("Allocation requests"), left));
    leftLayout->addWidget(requests_, 1);

    auto* right = new QWidget(this);
    right->setMinimumWidth(325);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    auto* benchmarkRow = new QHBoxLayout;
    benchmarkRow->addWidget(new QLabel(tr("Scheduling comparison"), right), 1);
    benchmarkRow->addWidget(benchmark_);
    rightLayout->addLayout(benchmarkRow);
    rightLayout->addWidget(chart_);
    rightLayout->addWidget(new QLabel(tr("Waiting lists"), right));
    rightLayout->addWidget(waitlist_, 1);

    auto* panels = new QSplitter(this);
    panels->setChildrenCollapsible(false);
    panels->addWidget(left);
    panels->addWidget(right);
    panels->setStretchFactor(0, 2);
    panels->setStretchFactor(1, 1);
    panels->setSizes({740, 410});
    layout->addWidget(panels, 1);

    pid_->setObjectName(QStringLiteral("seatWorkerPid"));
    policy_->setObjectName(QStringLiteral("seatPolicy"));
    courses_->setObjectName(QStringLiteral("seatCourses"));
    requests_->setObjectName(QStringLiteral("seatRequests"));
    waitlist_->setObjectName(QStringLiteral("seatWaitlist"));
    benchmark_->setObjectName(QStringLiteral("seatCompare"));
    chart_->setObjectName(QStringLiteral("seatPerformanceChart"));
    chart_->setAccessibleName(tr("Measured Priority and Round Robin benchmark results"));

    connect(policy_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        process_.submit(encodeControl({ControlType::SetPolicy, static_cast<std::uint8_t>(index)}));
    });
    connect(benchmark_, &QPushButton::clicked, this, [this] {
        if (process_.submit(encodeControl({ControlType::Compare}))) {
            chart_->clear();
            benchmark_->setEnabled(false);
        }
    });
    connect(refresh_, &QPushButton::clicked, &process_, &app::WorkerProcess::refresh);
    connect(&process_, &app::WorkerProcess::frameReceived, this, &SeatTab::receive);
    connect(&process_, &app::WorkerProcess::channelError, status_, &QLabel::setText);
    connect(&process_, &app::WorkerProcess::exited, this, &SeatTab::stopped);
    auto* updates = new QTimer(this);
    connect(updates, &QTimer::timeout, this, [this] {
        if (metrics_.paused) {
            publishMetrics();
        } else {
            process_.refresh();
        }
    });
    updates->start(300);
    if (group) {
        connect(group, &app::WorkerGroup::changed, this, [this, group] {
            if (metrics_.paused != group->paused()) {
                metrics_.paused = group->paused();
                metrics_.requestsPerSecond = 0;
                previousSnapshotUs_.reset();
                publishMetrics();
            }
        });
    }

    setRunning(false);
    if (!fifoDirectory.isEmpty() && process_.start(group, app::WorkerRole::Seat)) {
        pid_->setText(QString::number(process_.pid()));
    } else {
        pid_->setText(tr("Unavailable"));
        status_->setText(tr("Seat Allocator could not start"));
    }
}

void SeatTab::setRunning(bool running)
{
    policy_->setEnabled(running);
    refresh_->setEnabled(running);
    benchmark_->setEnabled(running);
}

void SeatTab::showOutcome(const ipc::Message& result)
{
    const auto row = rows_.find(result.requestId);
    if (row == rows_.end()) {
        return;
    }
    auto* outcome = requests_->item(row->second, 3);
    const bool duplicate = outcome->data(Qt::UserRole).toBool();
    switch (result.allocation) {
    case ipc::AllocationStatus::Allocated:
        outcome->setText(duplicate ? tr("Already allocated") : tr("Allocated"));
        break;
    case ipc::AllocationStatus::Waitlisted:
    {
        const auto position = outcome->data(Qt::UserRole + 1).toString();
        outcome->setText(duplicate ? tr("Already waitlisted") : tr("Waitlisted"));
        outcome->setToolTip(tr("Waitlist position %1").arg(position));
        if (!duplicate) {
            appendRow(*waitlist_, {amount(result.studentId), courseName(result.courseId), position});
        }
        break;
    }
    case ipc::AllocationStatus::Skipped:
        outcome->setText(tr("Timetable clash"));
        break;
    case ipc::AllocationStatus::Pending:
        break;
    }
}

void SeatTab::receive(const ipc::Frame& frame)
{
    if (const auto result = ipc::decode(frame); result && result->type == ipc::MessageType::AllocationResult) {
        showOutcome(*result);
        emit allocationReceived(frame);
        return;
    }
    const auto event = decodeControl(frame);
    if (!event) {
        status_->setText(tr("Ignored a malformed worker frame"));
        return;
    }

    switch (event->type) {
    case ControlType::Stats: {
        if (!refresh_->isEnabled()) {
            setRunning(true);
        }
        const auto flags = event->detail;
        activity_->setText(tr("Receiver %1 · Allocator %2 · %3 KiB stack")
            .arg(flags & ReceiverActive ? tr("active") : tr("idle"),
                 flags & AllocatorBusy ? tr("busy") : tr("idle"), amount(event->third / 1024)));
        // Stats starts a fresh snapshot even if the previous report was cut
        // short by a full pipe. Only publish on receipt of its final frame.
        queueSample_.emplace();
        queueSample_->queue = event->first;
        queueSample_->processed = event->second;
        emit allocationProgress(event->second, event->first);
        queue_->setText(tr("%1 pending · %2 processed").arg(amount(event->first), amount(event->second)));
        deliveries_->setToolTip(flags & PortalConnected ? tr("Student Portal reader connected")
                                                         : tr("Waiting for the Student Portal reader"));
        break;
    }
    case ControlType::CourseStats: {
        const auto index = courseIndex(event->first);
        if (index < courses.size() && event->second <= rules[index].capacity) {
            const auto row = static_cast<int>(index);
            courses_->item(row, 2)->setText(amount(event->second));
            courses_->item(row, 3)->setText(amount(rules[index].capacity - event->second));
            courses_->item(row, 4)->setText(amount(event->third));
        }
        break;
    }
    case ControlType::Queued:
        rows_.emplace(event->first, requests_->rowCount());
        appendRow(*requests_, {amount(event->first), amount(event->second), courseName(event->third),
                               tr("Queued")});
        status_->setText(tr("Receiving timetable validations"));
        break;
    case ControlType::Comparison:
        if (event->detail <= static_cast<std::uint8_t>(Policy::RoundRobin)) {
            chart_->add(event->detail, {event->first, event->second, event->third});
            if (event->detail == static_cast<std::uint8_t>(Policy::RoundRobin)) {
                benchmark_->setEnabled(true);
            }
        }
        break;
    case ControlType::OutputStats:
        deliveries_->setText(tr("%1 awaiting delivery").arg(amount(event->first)));
        break;
    case ControlType::AllocationQueue:
        if (queueSample_) {
            queueSample_->pending = queueSample_->queue + event->detail;
            queueSample_->peakQueue = event->first;
            snapshotUs_ = event->second;
        }
        break;
    case ControlType::AllocationTotals:
        updateMetrics(*event);
        break;
    case ControlType::WaitlistPosition:
        if (const auto row = rows_.find(event->first); row != rows_.end()) {
            requests_->item(row->second, 3)->setData(Qt::UserRole + 1, amount(event->second));
        }
        break;
    case ControlType::Notice:
        switch (static_cast<Notice>(event->detail)) {
        case Notice::BadGuiFrame:
            status_->setText(tr("Worker ignored a malformed control frame"));
            break;
        case Notice::BadValidationFrame:
            status_->setText(tr("Ignored malformed timetable data"));
            break;
        case Notice::UnknownCourse:
            status_->setText(tr("Ignored request %1 for an unknown course").arg(amount(event->first)));
            break;
        case Notice::DuplicateRequestId:
            status_->setText(tr("Ignored repeated request ID %1").arg(amount(event->first)));
            break;
        case Notice::DuplicateRegistration: {
            const auto row = rows_.find(event->first);
            if (row != rows_.end()) {
                requests_->item(row->second, 3)->setData(Qt::UserRole, true);
            }
            break;
        }
        case Notice::ClashDisconnected:
            status_->setText(tr("Timetable peer disconnected · waiting to reconnect"));
            break;
        }
        break;
    case ControlType::SetPolicy:
    case ControlType::Compare:
        break;
    }
}

void SeatTab::publishMetrics()
{
    metrics_.time = std::chrono::steady_clock::now();
    emit allocationMeasured(metrics_);
}

void SeatTab::updateMetrics(const Control& totals)
{
    if (!queueSample_) {
        return;
    }
    const auto queue = *queueSample_;
    queueSample_.reset();
    if (!metrics_.paused) {
        if (!previousSnapshotUs_) {
            previousSnapshotUs_ = snapshotUs_;
            previousProcessed_ = queue.processed;
        } else if (snapshotUs_ - *previousSnapshotUs_ >= 200000) {
            const auto intervalUs = snapshotUs_ - *previousSnapshotUs_;
            metrics_.requestsPerSecond = (queue.processed - previousProcessed_) * 1000000.0 / intervalUs;
            previousSnapshotUs_ = snapshotUs_;
            previousProcessed_ = queue.processed;
        }
    }
    metrics_.queue = queue.queue;
    metrics_.pending = queue.pending;
    metrics_.peakQueue = queue.peakQueue;
    metrics_.processed = queue.processed;
    metrics_.allocated = totals.first;
    metrics_.waitlisted = totals.second;
    metrics_.meanWaitMs = queue.processed ? totals.third / (1000.0 * queue.processed) : 0;
    publishMetrics();
}

void SeatTab::stopped(int status)
{
    const auto lastPid = pid_->text();
    pid_->setText(tr("%1 (stopped)").arg(lastPid));
    activity_->setText(tr("Stopped"));
    setRunning(false);
    if (status >= 0 && WIFSIGNALED(status)) {
        status_->setText(tr("Seat Allocator stopped on signal %1").arg(WTERMSIG(status)));
    } else if (status >= 0 && WIFEXITED(status)) {
        status_->setText(tr("Seat Allocator exited with status %1").arg(WEXITSTATUS(status)));
    } else {
        status_->setText(tr("Seat Allocator stopped"));
    }
    for (int row = 0; row < requests_->rowCount(); ++row) {
        auto* outcome = requests_->item(row, 3);
        if (outcome->text() == tr("Queued")) {
            outcome->setText(tr("Interrupted"));
        }
    }
    emit workerStopped();
}

} // namespace b18::seat
