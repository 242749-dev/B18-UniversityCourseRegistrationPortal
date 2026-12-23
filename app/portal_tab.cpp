#include "portal_tab.h"

#include "performance_chart.h"
#include "dashboard_style.h"

#include "course_catalog.h"
#include "student_portal/control.h"
#include "student_portal/scheduling.h"

#include <QComboBox>
#include <QDateTime>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <sys/wait.h>

namespace b18::portal {
namespace {

QString amount(std::uint64_t value)
{
    return QString::number(static_cast<qulonglong>(value));
}

QString measured(std::uint64_t value)
{
    return QString::number(value / 1000.0, 'f', 2);
}

} // namespace

PortalTab::PortalTab(QWidget* parent, app::WorkerGroup* group)
    : QWidget(parent), student_(new QLineEdit(this)), course_(new QComboBox(this)),
      policy_(new QComboBox(this)), batchSize_(new QSpinBox(this)),
      register_(new QPushButton(tr("Submit request"), this)),
      batch_(new QPushButton(tr("Submit batch"), this)),
      cancel_(new QPushButton(tr("Cancel Registration"), this)),
      leave_(new QPushButton(tr("Leave Waitlist"), this)),
      compare_(new QPushButton(tr("Run benchmark"), this)),
      refresh_(new QPushButton(tr("Refresh stats"), this)), pid_(new QLabel(tr("Starting"), this)),
      queue_(new QLabel(QStringLiteral("—"), this)), activity_(new QLabel(QStringLiteral("—"), this)),
      counts_(new QLabel(this)), requests_(new QTableWidget(0, 7, this)),
      log_(new QPlainTextEdit(this)), chart_(new app::PerformanceChart({tr("FCFS"), tr("SJF")},
          tr("Run the benchmark to compare both policies on the same 12 requests."), this))
{
    namespace ui = app::ui;
    auto* layout = ui::pageLayout(this);
    auto* metrics = new QHBoxLayout;
    metrics->setSpacing(10);
    const std::array<QString, 6> captions{tr("Pending"), tr("Allocated"), tr("Waitlisted"),
                                          tr("Rejected"), tr("Cancelled"), tr("Left waitlist")};
    const std::array<ui::Tone, 6> tones{ui::Tone::Info, ui::Tone::Success, ui::Tone::Warning,
                                      ui::Tone::Error, ui::Tone::Neutral, ui::Tone::Neutral};
    for (std::size_t i = 0; i < captions.size(); ++i) {
        countCards_[i] = ui::metric(*metrics, this, captions[i], tones[i]);
    }
    layout->addLayout(metrics);

    chart_->setObjectName(QStringLiteral("portalPerformanceChart"));
    chart_->setAccessibleName(tr("Measured FCFS and SJF benchmark results"));
    student_->setPlaceholderText(tr("Numeric ID"));
    student_->setObjectName(QStringLiteral("portalStudentId"));
    course_->setObjectName(QStringLiteral("portalCourse"));
    pid_->setObjectName(QStringLiteral("portalWorkerPid"));
    requests_->setObjectName(QStringLiteral("portalRequests"));
    batchSize_->setObjectName(QStringLiteral("portalBatchSize"));
    batch_->setObjectName(QStringLiteral("portalSubmitBatch"));
    cancel_->setObjectName(QStringLiteral("portalCancelRegistration"));
    leave_->setObjectName(QStringLiteral("portalLeaveWaitlist"));
    compare_->setObjectName(QStringLiteral("portalCompare"));
    student_->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[1-9][0-9]{0,19}")), student_));
    for (const auto& course : courses) {
        course_->addItem(QString::fromUtf8(course.name), QVariant::fromValue<qulonglong>(course.id));
    }
    policy_->addItems({tr("FCFS · Arrival order"), tr("SJF · Shortest job")});
    batchSize_->setRange(2, 100);
    batchSize_->setValue(10);
    batchSize_->setAccessibleName(tr("Number of simultaneous requests"));
    ui::button(register_, "primary");
    ui::button(cancel_, "danger");

    auto* registration = ui::card(this);
    auto* formHeader = new QHBoxLayout;
    formHeader->addWidget(ui::text(tr("New registration"), "section", this), 1);
    auto* batchLabel = ui::text(tr("Batch size"), "field", this);
    batchLabel->setBuddy(batchSize_);
    formHeader->addWidget(batchLabel);
    formHeader->addWidget(batchSize_);
    formHeader->addWidget(batch_);
    registration->addLayout(formHeader);

    auto* form = new QGridLayout;
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(4);
    const std::array<QString, 3> fields{tr("&Student ID"), tr("&Course"), tr("Scheduling &policy")};
    const std::array<QWidget*, 3> inputs{student_, course_, policy_};
    for (int i = 0; i < 3; ++i) {
        auto* label = ui::text(fields[i], "field", this);
        label->setBuddy(inputs[i]);
        form->addWidget(label, 0, i);
        form->addWidget(inputs[i], 1, i);
    }
    form->addWidget(register_, 1, 3);
    form->setColumnStretch(0, 1);
    form->setColumnStretch(1, 3);
    form->setColumnStretch(2, 1);
    registration->addLayout(form);
    layout->addWidget(registration->parentWidget());

    ui::table(*requests_, {tr("ID"), tr("Student"), tr("Course"), tr("Status"), tr("Wait"),
                           tr("Total"), tr("Pos.")}, 3, 3);
    requests_->setSelectionMode(QAbstractItemView::SingleSelection);
    requests_->horizontalHeader()->setMinimumSectionSize(34);
    requests_->horizontalHeaderItem(4)->setToolTip(tr("Scheduling wait in milliseconds"));
    requests_->horizontalHeaderItem(5)->setToolTip(tr("Scheduling turnaround in milliseconds"));
    requests_->horizontalHeaderItem(6)->setToolTip(tr("Waitlist position"));
    for (const auto& column : {std::pair<int, int>{0, 37}, {1, 71}, {2, 76}, {4, 59}, {5, 61}, {6, 36}}) {
        requests_->horizontalHeader()->setSectionResizeMode(column.first, QHeaderView::Interactive);
        requests_->setColumnWidth(column.first, column.second);
    }
    auto* history = ui::card(this);
    auto* historyTitle = new QHBoxLayout;
    historyTitle->addWidget(ui::text(tr("Registration history"), "section", this), 1);
    historyTitle->addWidget(ui::text(tr("Timings in ms"), "muted", this));
    history->addLayout(historyTitle);
    history->addWidget(requests_, 1);
    auto* actions = new QHBoxLayout;
    actions->addWidget(cancel_);
    actions->addWidget(leave_);
    actions->addStretch();
    history->addLayout(actions);

    auto* benchmark = ui::card(this);
    auto* benchmarkHeader = new QHBoxLayout;
    benchmarkHeader->addWidget(ui::text(tr("FCFS vs SJF"), "section", this), 1);
    benchmarkHeader->addWidget(compare_);
    benchmark->addLayout(benchmarkHeader);
    benchmark->addWidget(ui::text(tr("Scheduling benchmark · 12 requests per policy"), "muted", this));
    benchmark->addWidget(chart_, 1);

    auto* panels = new QHBoxLayout;
    panels->setSpacing(12);
    panels->addWidget(history->parentWidget(), 5);
    panels->addWidget(benchmark->parentWidget(), 3);
    layout->addLayout(panels, 1);

    auto* live = ui::card(this);
    live->setContentsMargins(12, 7, 12, 7);
    auto* liveRow = new QHBoxLayout;
    auto* events = new QPushButton(tr("Event log"), this);
    events->setCheckable(true);
    liveRow->addWidget(ui::text(tr("Worker PID"), "field", this));
    liveRow->addWidget(pid_);
    liveRow->addSpacing(8);
    liveRow->addWidget(queue_, 1);
    liveRow->addWidget(refresh_);
    liveRow->addWidget(events);
    live->addLayout(liveRow);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(300);
    log_->setAccessibleName(tr("Worker event log"));
    log_->setFixedHeight(95);
    live->addWidget(activity_);
    live->addWidget(counts_);
    live->addWidget(log_);
    activity_->hide();
    counts_->hide();
    log_->hide();
    connect(events, &QPushButton::toggled, this, [this](bool open) {
        activity_->setVisible(open);
        counts_->setVisible(open);
        log_->setVisible(open);
    });
    layout->addWidget(live->parentWidget());

    connect(register_, &QPushButton::clicked, this, [this] { submit(1); });
    connect(student_, &QLineEdit::returnPressed, this, [this] { submit(1); });
    connect(batch_, &QPushButton::clicked, this, [this] { submit(batchSize_->value()); });
    connect(requests_, &QTableWidget::itemSelectionChanged, this, &PortalTab::updateRemovalButtons);
    connect(cancel_, &QPushButton::clicked, this, [this] { removeSelected(ipc::AllocationStatus::Allocated); });
    connect(leave_, &QPushButton::clicked, this, [this] { removeSelected(ipc::AllocationStatus::Waitlisted); });
    connect(policy_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        process_.submit(encodeControl({ControlType::SetPolicy, static_cast<std::uint8_t>(index)}));
    });
    connect(compare_, &QPushButton::clicked, this, [this] {
        if (process_.submit(encodeControl({ControlType::Compare}))) {
            chart_->clear();
            compare_->setEnabled(false);
        }
    });
    connect(refresh_, &QPushButton::clicked, &process_, &PortalProcess::refresh);
    connect(&process_, &PortalProcess::frameReceived, this, &PortalTab::receive);
    connect(&process_, &PortalProcess::channelError, this, &PortalTab::log);
    connect(&process_, &PortalProcess::exited, this, &PortalTab::stopped);
    auto* updates = new QTimer(this);
    connect(updates, &QTimer::timeout, &process_, &PortalProcess::refresh);
    updates->start(300);

    updateCounts();
    setRunning(false);
    if (process_.start(group, app::WorkerRole::Portal)) {
        workerPid_ = process_.pid();
        pid_->setText(QString::number(workerPid_));
        log(tr("Started worker PID %1. IPC directory: %2").arg(workerPid_).arg(process_.fifoDirectory()));
    } else {
        pid_->setText(tr("Unavailable"));
    }
}

void PortalTab::setRunning(bool running)
{
    register_->setEnabled(canRegister());
    batch_->setEnabled(canRegister());
    compare_->setEnabled(running && !closing_);
    refresh_->setEnabled(running && !closing_);
    policy_->setEnabled(running && !closing_);
    updateRemovalButtons();
}

void PortalTab::setRemovalHandler(std::function<bool(const ipc::Frame&)> handler)
{
    submitRemoval_ = std::move(handler);
    updateRemovalButtons();
}

void PortalTab::updateRemovalButtons()
{
    const auto selected = requests_->selectionModel()->selectedRows();
    const auto row = selected.empty() ? -1 : selected.front().row();
    const auto* state = requests_->item(row, 3);
    const bool enabled = state && canRegister() && submitRemoval_
        && !pendingRemovals_.count(requests_->item(row, 0)->text().toULongLong());
    cancel_->setEnabled(enabled && state->data(Qt::UserRole).toInt() == static_cast<int>(RequestState::Completed));
    leave_->setEnabled(enabled && state->data(Qt::UserRole).toInt() == static_cast<int>(RequestState::Waiting));
}

void PortalTab::removeSelected(ipc::AllocationStatus status)
{
    const auto selected = requests_->selectionModel()->selectedRows();
    if (selected.empty() || !(status == ipc::AllocationStatus::Allocated ? cancel_ : leave_)->isEnabled()) {
        return;
    }
    const int row = selected.front().row();
    const ipc::Message request{ipc::MessageType::RemovalRequest, ipc::ValidationStatus::Pending, status,
                               requests_->item(row, 0)->text().toULongLong(),
                               requests_->item(row, 1)->text().toULongLong(),
                               requests_->item(row, 2)->data(Qt::UserRole).toULongLong()};
    if (submitRemoval_(*ipc::encode(request))) {
        pendingRemovals_.insert(request.requestId);
        updateRemovalButtons();
    } else {
        log(tr("Could not send the removal request."));
    }
}

void PortalTab::updateWaitlistPosition(qulonglong requestId, qulonglong position)
{
    const auto row = rows_.find(requestId);
    if (row != rows_.end()) {
        auto* status = requests_->item(row->second, 3);
        status->setData(Qt::UserRole + 1, position);
        if (status->data(Qt::UserRole).toInt() == static_cast<int>(RequestState::Waiting)) {
            requests_->item(row->second, 6)->setText(amount(position));
        }
    }
}

void PortalTab::submit(int count)
{
    if (!canRegister()) {
        return;
    }
    bool valid = false;
    const auto studentId = student_->text().toULongLong(&valid);
    if (!valid || studentId == 0 || !student_->hasAcceptableInput()) {
        log(tr("Enter a valid nonzero student ID before submitting."));
        student_->setFocus();
        return;
    }

    const auto courseId = course_->currentData().toULongLong();
    int submitted = 0;
    for (int index = 0; index < count; ++index) {
        if (!submitRegistration(studentId, courseId)) {
            break;
        }
        ++submitted;
    }
    if (submitted > 0) {
        log(tr("Submitted %n registration request(s).", nullptr, submitted));
        requests_->scrollToBottom();
    }
}

std::uint64_t PortalTab::submitRegistration(std::uint64_t studentId, std::uint64_t courseId)
{
    const auto course = std::find_if(courses.begin(), courses.end(), [courseId](const Course& entry) {
        return entry.id == courseId;
    });
    if (!canRegister() || studentId == 0 || course == courses.end()) {
        return 0;
    }
    const ipc::Message request{ipc::MessageType::RegistrationRequest, ipc::ValidationStatus::Pending,
                               ipc::AllocationStatus::Pending, nextRequest_++, studentId, courseId};
    const auto frame = ipc::encode(request);
    if (!frame || !process_.submit(*frame)) {
        return 0;
    }
    const int row = requests_->rowCount();
    requests_->insertRow(row);
    rows_.emplace(request.requestId, row);
    requests_->setItem(row, 0, new QTableWidgetItem(amount(request.requestId)));
    requests_->setItem(row, 1, new QTableWidgetItem(amount(studentId)));
    requests_->item(row, 1)->setToolTip(amount(studentId));
    requests_->setItem(row, 2, new QTableWidgetItem(QString::fromUtf8(course->name).section(QStringLiteral(" · "), 0, 0)));
    requests_->item(row, 2)->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(courseId));
    requests_->item(row, 2)->setToolTip(QString::fromUtf8(course->name));
    requests_->setItem(row, 3, new QTableWidgetItem);
    requests_->setItem(row, 4, new QTableWidgetItem(QStringLiteral("—")));
    requests_->setItem(row, 5, new QTableWidgetItem(QStringLiteral("—")));
    requests_->setItem(row, 6, new QTableWidgetItem(QStringLiteral("—")));
    setStatus(request.requestId, RequestState::Queued);
    emit registrationSubmitted(request.requestId);
    return request.requestId;
}

void PortalTab::finishSubmitting()
{
    closing_ = true;
    setRunning(workerReady_);
}

void PortalTab::receive(const ipc::Frame& frame)
{
    if (const auto result = ipc::decode(frame)) {
        switch (result->type) {
        case ipc::MessageType::RegistrationUpdate:
            receiveUpdate(*result);
            return;
        case ipc::MessageType::TimetableRelease:
        case ipc::MessageType::PromotionRequest:
        case ipc::MessageType::PromotionSettlement:
            emit timetableFeedback(frame);
            return;
        case ipc::MessageType::AllocationResult:
            break;
        default:
            return;
        }
        emit allocationReceived(frame);
        emit timetableFeedback(frame);
        RequestState state = RequestState::Rejected;
        QString outcome = tr("timetable clash");
        if (result->allocation == ipc::AllocationStatus::Allocated) {
            state = RequestState::Completed;
            outcome = tr("seat confirmed");
        } else if (result->allocation == ipc::AllocationStatus::Waitlisted) {
            state = RequestState::Waiting;
            outcome = tr("waiting list entry confirmed");
        }
        setStatus(result->requestId, state);
        log(tr("Request %1 — %2.").arg(amount(result->requestId), outcome));
        return;
    }
    const auto event = decodeControl(frame);
    if (!event) {
        log(tr("Ignored a malformed worker frame."));
        return;
    }

    switch (event->type) {
    case ControlType::Stats:
        if (!workerReady_) {
            workerReady_ = true;
            setRunning(true);
            emit registrationAvailabilityChanged();
        }
        queue_->setText(tr("%1 queued · %2 serviced").arg(amount(event->first), amount(event->second)));
        activity_->setText((event->detail & SchedulerBusy)
            ? tr("Receiver active · scheduler running") : tr("Receiver active · scheduler idle"));
        activity_->setToolTip(tr("Scheduler stack: %1 MiB. Clash FIFO: %2. Seat FIFO: %3.")
            .arg(amount(event->third / (1024 * 1024)),
                 (event->detail & ClashConnected) ? tr("connected") : tr("waiting for reader"),
                 (event->detail & SeatPeerSeen) ? tr("receiving") : tr("waiting for results")));
        break;
    case ControlType::Serviced:
        if (const auto row = rows_.find(event->first); row != rows_.end()) {
            requests_->item(row->second, 4)->setText(measured(event->second));
            requests_->item(row->second, 5)->setText(measured(event->third));
            setStatus(event->first, RequestState::PendingIntegration);
        }
        break;
    case ControlType::Forwarded:
        setStatus(event->first, RequestState::AwaitingAllocation);
        break;
    case ControlType::Rejected:
        setStatus(event->first, RequestState::Rejected);
        log(tr("Request %1 rejected because the course is unknown.").arg(amount(event->first)));
        break;
    case ControlType::Comparison:
        if (event->detail <= static_cast<std::uint8_t>(Policy::Sjf)) {
            chart_->add(event->detail, {event->first, event->second, event->third});
            log(tr("%1 benchmark: %2 ms mean wait, %3 ms mean turnaround, %4 requests/s.")
                .arg(event->detail == 0 ? QStringLiteral("FCFS") : QStringLiteral("SJF"),
                     measured(event->first), measured(event->second), measured(event->third)));
            if (!closing_ && event->detail == static_cast<std::uint8_t>(Policy::Sjf)) {
                compare_->setEnabled(true);
            }
        }
        break;
    case ControlType::Notice:
        switch (static_cast<Notice>(event->detail)) {
        case Notice::BadGuiFrame: log(tr("Worker rejected an invalid registration frame.")); break;
        case Notice::BadSeatFrame: log(tr("Worker ignored an invalid or partial seat FIFO frame.")); break;
        case Notice::UnknownResult: log(tr("Worker ignored a seat result that matched no outstanding request.")); break;
        case Notice::ClashUnavailable: log(tr("Clash FIFO unavailable. Unsent requests stay pending and will retry.")); break;
        case Notice::SeatDisconnected: log(tr("Seat FIFO disconnected. Forwarded requests still await an allocation result.")); break;
        case Notice::ComparisonQueued: log(tr("Queued a benchmark with 12 requests per policy.")); break;
        case Notice::ComparisonAlreadyQueued: log(tr("A benchmark is already queued or running.")); break;
        case Notice::DuplicateRequest: log(tr("Worker ignored a duplicate request ID.")); break;
        }
        break;
    case ControlType::SetPolicy:
    case ControlType::Compare:
        log(tr("Ignored an unexpected control frame from the worker."));
        break;
    }
}

void PortalTab::receiveUpdate(const ipc::Message& result)
{
    using A = ipc::AllocationStatus;
    if (result.allocation == A::Allocated) {
        setStatus(result.requestId, RequestState::Completed, true);
        log(tr("Request %1 — promoted from the waitlist.").arg(amount(result.requestId)));
        return;
    }
    if (result.allocation == A::Cancelled || result.allocation == A::LeftWaitlist) {
        setStatus(result.requestId, result.allocation == A::Cancelled
            ? RequestState::Cancelled : RequestState::LeftWaitlist, true);
        log(result.allocation == A::Cancelled
            ? tr("Request %1 — registration cancelled.").arg(amount(result.requestId))
            : tr("Request %1 — left the waitlist.").arg(amount(result.requestId)));
    } else {
        log(tr("Request %1 — the registration changed before it could be removed.").arg(amount(result.requestId)));
    }
    if (pendingRemovals_.erase(result.requestId)) {
        updateRemovalButtons();
        emit removalFinished();
    }
}

void PortalTab::setStatus(std::uint64_t requestId, RequestState state, bool update)
{
    const auto row = rows_.find(requestId);
    if (row == rows_.end()) {
        return;
    }
    const std::array<QString, 9> names{
        tr("Queued"), tr("Pending integration"), tr("Awaiting allocation"),
        tr("Completed"), tr("Rejected"), tr("Waiting list"), tr("Interrupted"),
        tr("Cancelled"), tr("Left waitlist")
    };
    auto* item = requests_->item(row->second, 3);
    const auto previous = item->data(Qt::UserRole);
    if (previous.isValid() && previous.toInt() >= static_cast<int>(RequestState::Completed)
        && (!update || (previous.toInt() != static_cast<int>(RequestState::Completed)
                        && previous.toInt() != static_cast<int>(RequestState::Waiting)))) {
        return;
    }
    if (previous.isValid()) {
        --totals_[previous.toInt()];
    }
    ++totals_[static_cast<std::size_t>(state)];
    item->setData(Qt::UserRole, static_cast<int>(state));
    item->setText(names[static_cast<std::size_t>(state)]);
    using app::ui::Tone;
    const std::array<Tone, 9> tones{Tone::Info, Tone::Info, Tone::Info, Tone::Success, Tone::Error,
                                    Tone::Warning, Tone::Error, Tone::Neutral, Tone::Neutral};
    app::ui::status(item, tones[static_cast<std::size_t>(state)]);
    const auto position = item->data(Qt::UserRole + 1);
    requests_->item(row->second, 6)->setText(state == RequestState::Waiting && position.isValid()
        ? amount(position.toULongLong()) : QStringLiteral("—"));
    updateRemovalButtons();
    updateCounts();
    if (!update && state >= RequestState::Completed) {
        emit registrationFinished(requestId, state == RequestState::Interrupted);
    }
}

void PortalTab::updateCounts()
{
    const std::array<int, 6> values{pendingRegistrations(), totals_[3], totals_[5], totals_[4], totals_[7], totals_[8]};
    for (std::size_t index = 0; index < values.size(); ++index) {
        countCards_[index]->setNum(values[index]);
    }
    counts_->setText(tr("Pending %1   Completed %2   Rejected %3   Waiting %4   Interrupted %5   Cancelled %6   Left waitlist %7")
        .arg(pendingRegistrations()).arg(totals_[3]).arg(totals_[4])
        .arg(totals_[5]).arg(totals_[6]).arg(totals_[7]).arg(totals_[8]));
}

void PortalTab::stopped(int status)
{
    workerReady_ = false;
    setRunning(false);
    pid_->setText(tr("%1 (stopped)").arg(workerPid_));
    activity_->setText(tr("Stopped"));
    queue_->setText(QStringLiteral("—"));
    interruptPending();

    if (status >= 0 && WIFSIGNALED(status)) {
        log(tr("Worker terminated by signal %1 and was reaped.").arg(WTERMSIG(status)));
    } else if (status >= 0 && WIFEXITED(status)) {
        log(tr("Worker exited with code %1 and was reaped.").arg(WEXITSTATUS(status)));
    } else {
        log(tr("The worker is no longer running."));
    }
}

void PortalTab::registrationUnavailable()
{
    if (!registrationAvailable_) {
        return;
    }
    registrationAvailable_ = false;
    register_->setEnabled(false);
    batch_->setEnabled(false);
    updateRemovalButtons();
    interruptPending();
    emit registrationAvailabilityChanged();
    log(tr("A registration worker stopped. Restart the portal to resume registration."));
}

void PortalTab::interruptPending()
{
    const bool interruptedRemoval = !pendingRemovals_.empty();
    pendingRemovals_.clear();
    for (const auto& row : rows_) {
        const auto state = static_cast<RequestState>(requests_->item(row.second, 3)->data(Qt::UserRole).toInt());
        if (state == RequestState::Queued || state == RequestState::PendingIntegration
            || state == RequestState::AwaitingAllocation) {
            setStatus(row.first, RequestState::Interrupted);
        }
    }
    if (interruptedRemoval) {
        emit removalFinished();
    }
}

void PortalTab::log(const QString& message)
{
    log_->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))
                          + QStringLiteral("  ") + message);
}

} // namespace b18::portal
