#include "seat_tab.h"

#include "performance_chart.h"
#include "dashboard_style.h"
#include "seat_allocator/control.h"
#include "seat_allocator/scheduling.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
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
    namespace ui = app::ui;
    auto* layout = ui::pageLayout(this);

    auto* capacityTitle = new QHBoxLayout;
    capacityTitle->addWidget(ui::text(tr("Course capacity"), "section", this), 1);
    auto* capacityDetails = new QPushButton(tr("Capacity details"), this);
    capacityDetails->setCheckable(true);
    capacityTitle->addWidget(capacityDetails);
    layout->addLayout(capacityTitle);

    auto* courseCards = new QHBoxLayout;
    courseCards->setSpacing(10);
    ui::table(*courses_, {tr("Course"), tr("Total"), tr("Occupied"), tr("Available"), tr("Waitlisted")}, 0);
    for (std::size_t index = 0; index < courses.size(); ++index) {
        const auto name = courseName(courses[index].id);
        const auto total = rules[index].capacity;
        appendRow(*courses_, {name, amount(total), QStringLiteral("0"), amount(total), QStringLiteral("0")});
        auto* course = ui::card(this);
        auto* code = ui::text(name.section(QStringLiteral(" · "), 0, 0), "section", this);
        course->addWidget(code);
        auto* fullName = ui::text(name.section(QStringLiteral(" · "), 1), "muted", this);
        course->addWidget(fullName, 1);
        availability_[index] = ui::text(tr("%1 available").arg(total), "metric", this);
        course->addWidget(availability_[index]);
        capacity_[index] = new QProgressBar(this);
        capacity_[index]->setRange(0, total);
        capacity_[index]->setValue(0);
        capacity_[index]->setFixedHeight(7);
        capacity_[index]->setTextVisible(false);
        capacity_[index]->setAccessibleName(tr("%1 seat utilization").arg(code->text()));
        course->addWidget(capacity_[index]);
        utilization_[index] = ui::text(tr("0 / %1 occupied · 0 waiting").arg(total), "muted", this);
        course->addWidget(utilization_[index]);
        courseCards->addWidget(course->parentWidget(), 1);
    }
    layout->addLayout(courseCards);
    courses_->setFixedHeight(169);
    courses_->hide();
    connect(capacityDetails, &QPushButton::toggled, courses_, &QTableWidget::setVisible);
    layout->addWidget(courses_);

    ui::table(*requests_, {tr("ID"), tr("Student"), tr("Course"), tr("Outcome")}, 3, 3);
    ui::table(*waitlist_, {tr("Student"), tr("Course"), tr("Position")}, 1);
    for (auto* table : {requests_, waitlist_}) {
        const int student = table == requests_ ? 1 : 0;
        const int course = student + 1;
        table->horizontalHeader()->setSectionResizeMode(student, QHeaderView::Interactive);
        table->setColumnWidth(student, 86);
        if (table == requests_) {
            table->horizontalHeader()->setSectionResizeMode(course, QHeaderView::Interactive);
            table->setColumnWidth(course, 92);
        }
    }
    auto* allocations = ui::card(this);
    allocations->addWidget(ui::text(tr("Allocation history"), "section", this));
    allocations->addWidget(requests_, 1);
    auto* waiting = ui::card(this);
    waiting->addWidget(ui::text(tr("Course waitlists"), "section", this));
    waiting->addWidget(waitlist_, 1);
    auto* left = new QVBoxLayout;
    left->setSpacing(12);
    left->addWidget(allocations->parentWidget(), 3);
    left->addWidget(waiting->parentWidget(), 2);

    auto* comparison = ui::card(this);
    auto* compareRow = new QHBoxLayout;
    compareRow->addWidget(ui::text(tr("Scheduling benchmark"), "section", this), 1);
    compareRow->addWidget(benchmark_);
    comparison->addLayout(compareRow);
    comparison->addWidget(ui::text(tr("Priority vs Round Robin · 12 requests per policy"), "muted", this));
    comparison->addWidget(chart_, 1);
    auto* policyRow = new QHBoxLayout;
    auto* policyLabel = ui::text(tr("Live scheduling &policy"), "field", this);
    policyLabel->setBuddy(policy_);
    policy_->addItem(tr("Priority"));
    policy_->addItem(tr("Round Robin · %1 ms").arg(quantum.count()));
    policyRow->addWidget(policyLabel, 1);
    policyRow->addWidget(policy_);
    comparison->addLayout(policyRow);

    auto* panels = new QHBoxLayout;
    panels->setSpacing(12);
    panels->addLayout(left, 3);
    panels->addWidget(comparison->parentWidget(), 2);
    layout->addLayout(panels, 1);

    auto* worker = ui::card(this);
    worker->setContentsMargins(12, 7, 12, 7);
    auto* workerRow = new QHBoxLayout;
    workerRow->addWidget(ui::text(tr("Worker PID"), "field", this));
    workerRow->addWidget(pid_);
    workerRow->addSpacing(8);
    workerRow->addWidget(queue_);
    workerRow->addSpacing(8);
    workerRow->addWidget(deliveries_, 1);
    auto* workerDetails = new QPushButton(tr("Worker details"), this);
    workerDetails->setCheckable(true);
    workerRow->addWidget(refresh_);
    workerRow->addWidget(workerDetails);
    worker->addLayout(workerRow);
    status_->setWordWrap(true);
    worker->addWidget(activity_);
    worker->addWidget(status_);
    activity_->hide();
    status_->hide();
    connect(workerDetails, &QPushButton::toggled, activity_, &QLabel::setVisible);
    connect(workerDetails, &QPushButton::toggled, status_, &QLabel::setVisible);
    layout->addWidget(worker->parentWidget());

    auto* metricsView = new app::AllocationMetricsView(this);
    auto* metricsToggle = new QPushButton(tr("Live metrics"), this);
    metricsToggle->setCheckable(true);
    workerRow->addWidget(metricsToggle);
    connect(metricsToggle, &QPushButton::toggled, metricsView, &QWidget::setVisible);
    metricsView->hide();
    layout->addWidget(metricsView);
    connect(this, &SeatTab::allocationMeasured, metricsView, &app::AllocationMetricsView::addSample);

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
    if (result.allocation != ipc::AllocationStatus::Waitlisted
        && result.allocation != ipc::AllocationStatus::RemovalRejected) {
        outcome->setToolTip({});
        const auto waiting = waitingRows_.find(result.requestId);
        if (waiting != waitingRows_.end()) {
            waitlist_->removeRow(waiting->second->row());
            waitingRows_.erase(waiting);
        }
    }
    switch (result.allocation) {
    case ipc::AllocationStatus::Allocated:
        app::ui::status(outcome, app::ui::Tone::Success);
        if (result.type == ipc::MessageType::RegistrationUpdate && !duplicate) {
            outcome->setText(tr("Promoted"));
        } else {
            outcome->setText(duplicate ? tr("Already allocated") : tr("Allocated"));
        }
        break;
    case ipc::AllocationStatus::Waitlisted:
    {
        app::ui::status(outcome, app::ui::Tone::Warning);
        const auto position = outcome->data(Qt::UserRole + 1).toString();
        outcome->setText(duplicate ? tr("Already waitlisted") : tr("Waitlisted"));
        outcome->setToolTip(tr("Waitlist position %1").arg(position));
        if (!duplicate) {
            appendRow(*waitlist_, {amount(result.studentId), courseName(result.courseId), position});
            waitingRows_.emplace(result.requestId, waitlist_->item(waitlist_->rowCount() - 1, 2));
        }
        break;
    }
    case ipc::AllocationStatus::Skipped:
        outcome->setText(tr("Timetable clash"));
        app::ui::status(outcome, app::ui::Tone::Error);
        break;
    case ipc::AllocationStatus::Cancelled:
        outcome->setText(tr("Cancelled"));
        app::ui::status(outcome, app::ui::Tone::Neutral);
        break;
    case ipc::AllocationStatus::LeftWaitlist:
        outcome->setText(tr("Left waitlist"));
        app::ui::status(outcome, app::ui::Tone::Neutral);
        break;
    case ipc::AllocationStatus::RemovalRejected:
    case ipc::AllocationStatus::Pending:
        break;
    }
}

void SeatTab::receive(const ipc::Frame& frame)
{
    if (const auto result = ipc::decode(frame); result && (result->type == ipc::MessageType::AllocationResult
                                                         || result->type == ipc::MessageType::RegistrationUpdate)) {
        showOutcome(*result);
        if (result->type == ipc::MessageType::AllocationResult) {
            emit allocationReceived(frame);
        }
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
            const auto total = rules[index].capacity;
            availability_[index]->setText(tr("%1 available").arg(total - event->second));
            capacity_[index]->setValue(event->second);
            utilization_[index]->setText(tr("%1 / %2 occupied · %3 waiting").arg(event->second).arg(total).arg(event->third));
        }
        break;
    }
    case ControlType::Queued:
        rows_.emplace(event->first, requests_->rowCount());
        appendRow(*requests_, {amount(event->first), amount(event->second),
                               courseName(event->third).section(QStringLiteral(" · "), 0, 0), tr("Queued")});
        app::ui::status(requests_->item(requests_->rowCount() - 1, 3), app::ui::Tone::Info);
        requests_->item(requests_->rowCount() - 1, 1)->setToolTip(amount(event->second));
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
            auto* outcome = requests_->item(row->second, 3);
            const auto position = amount(event->second);
            outcome->setData(Qt::UserRole + 1, position);
            if (outcome->text() == tr("Waitlisted") || outcome->text() == tr("Already waitlisted")) {
                outcome->setToolTip(tr("Waitlist position %1").arg(position));
            }
            if (const auto waiting = waitingRows_.find(event->first); waiting != waitingRows_.end()) {
                waiting->second->setText(position);
            }
        }
        emit waitlistPositionChanged(event->first, event->second);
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
    status_->show();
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
