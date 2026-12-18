#include "portal_tab.h"

#include "student_portal/control.h"
#include "student_portal/scheduling.h"

#include <QComboBox>
#include <QDateTime>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QSplitter>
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

class PerformanceChart : public QWidget {
public:
    explicit PerformanceChart(QWidget* parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(222);
        setObjectName(QStringLiteral("portalPerformanceChart"));
        setAccessibleName(tr("Measured FCFS and SJF benchmark results"));
    }

    void clear()
    {
        samples_ = {};
        setAccessibleDescription({});
        update();
    }

    void add(std::size_t policy, Metrics metrics)
    {
        samples_[policy] = metrics;
        if (samples_[0] && samples_[1]) {
            setAccessibleDescription(tr("FCFS: %1 ms mean wait, %2 ms mean turnaround, %3 requests/s. "
                                        "SJF: %4 ms mean wait, %5 ms mean turnaround, %6 requests/s.")
                .arg(measured(samples_[0]->meanWaitingUs), measured(samples_[0]->meanTurnaroundUs),
                     measured(samples_[0]->throughputMilliPerSecond), measured(samples_[1]->meanWaitingUs),
                     measured(samples_[1]->meanTurnaroundUs), measured(samples_[1]->throughputMilliPerSecond)));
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
                             tr("Run the benchmark to compare both policies on the same 12 requests."));
            return;
        }

        const QColor fcfs("#285f9e");
        const QColor sjf("#007a68");
        painter.setPen(fcfs);
        painter.drawText(12, 20, tr("FCFS"));
        painter.setPen(sjf);
        painter.drawText(65, 20, tr("SJF"));

        const std::array<QString, 3> headings{tr("Mean waiting (ms)"), tr("Mean turnaround (ms)"),
                                              tr("Throughput (requests/s)")};
        const auto values = [](const Metrics& metrics) {
            return std::array<std::uint64_t, 3>{metrics.meanWaitingUs, metrics.meanTurnaroundUs,
                                               metrics.throughputMilliPerSecond};
        };
        const auto first = values(*samples_[0]);
        const auto second = values(*samples_[1]);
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
            drawBar(first[metric], fcfs, y + 6);
            drawBar(second[metric], sjf, y + 22);
        }
    }

private:
    std::array<std::optional<Metrics>, 2> samples_{};
};

PortalTab::PortalTab(QWidget* parent)
    : QWidget(parent), student_(new QLineEdit(this)), course_(new QComboBox(this)),
      policy_(new QComboBox(this)), batchSize_(new QSpinBox(this)),
      register_(new QPushButton(tr("Submit request"), this)),
      batch_(new QPushButton(tr("Submit batch"), this)),
      compare_(new QPushButton(tr("Run benchmark"), this)),
      refresh_(new QPushButton(tr("Refresh stats"), this)), pid_(new QLabel(tr("Starting"), this)),
      queue_(new QLabel(QStringLiteral("—"), this)), activity_(new QLabel(QStringLiteral("—"), this)),
      counts_(new QLabel(this)), requests_(new QTableWidget(0, 6, this)),
      log_(new QPlainTextEdit(this)), chart_(new PerformanceChart(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);

    auto* heading = new QLabel(tr("Course registration"), this);
    QFont title = heading->font();
    title.setPointSize(title.pointSize() + 7);
    title.setBold(true);
    heading->setFont(title);
    layout->addWidget(heading);

    student_->setPlaceholderText(tr("Enter a numeric student ID"));
    student_->setObjectName(QStringLiteral("portalStudentId"));
    pid_->setObjectName(QStringLiteral("portalWorkerPid"));
    requests_->setObjectName(QStringLiteral("portalRequests"));
    batchSize_->setObjectName(QStringLiteral("portalBatchSize"));
    batch_->setObjectName(QStringLiteral("portalSubmitBatch"));
    compare_->setObjectName(QStringLiteral("portalCompare"));
    student_->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[1-9][0-9]{0,19}")), student_));
    for (const auto& course : courses) {
        course_->addItem(QString::fromUtf8(course.name), QVariant::fromValue<qulonglong>(course.id));
    }
    policy_->addItem(tr("FCFS (arrival order)"));
    policy_->addItem(tr("SJF (shortest ready job)"));
    batchSize_->setRange(2, 100);
    batchSize_->setValue(10);
    batchSize_->setAccessibleName(tr("Number of simultaneous requests"));
    auto* form = new QGridLayout;
    auto* studentLabel = new QLabel(tr("&Student ID"), this);
    auto* courseLabel = new QLabel(tr("&Course"), this);
    auto* policyLabel = new QLabel(tr("Scheduling &policy"), this);
    studentLabel->setBuddy(student_);
    courseLabel->setBuddy(course_);
    policyLabel->setBuddy(policy_);
    form->addWidget(studentLabel, 0, 0);
    form->addWidget(courseLabel, 0, 1);
    form->addWidget(policyLabel, 0, 2);
    form->addWidget(new QLabel(tr("Batch size"), this), 0, 4);
    form->addWidget(student_, 1, 0);
    form->addWidget(course_, 1, 1);
    form->addWidget(policy_, 1, 2);
    form->addWidget(register_, 1, 3);
    form->addWidget(batchSize_, 1, 4);
    form->addWidget(batch_, 1, 5);
    form->setColumnStretch(1, 1);
    layout->addLayout(form);

    auto* live = new QGroupBox(tr("Worker status"), this);
    auto* liveLayout = new QGridLayout(live);
    liveLayout->addWidget(new QLabel(tr("Process PID"), live), 0, 0);
    liveLayout->addWidget(pid_, 1, 0);
    liveLayout->addWidget(new QLabel(tr("Scheduling queue"), live), 0, 1);
    liveLayout->addWidget(queue_, 1, 1);
    liveLayout->addWidget(new QLabel(tr("Thread activity"), live), 0, 2);
    liveLayout->addWidget(activity_, 1, 2);
    liveLayout->addWidget(refresh_, 1, 3);
    liveLayout->setColumnStretch(2, 1);
    layout->addWidget(live);

    requests_->setHorizontalHeaderLabels({tr("Request"), tr("Student"), tr("Course"),
                                          tr("Status"), tr("Wait (ms)"), tr("Turnaround (ms)")});
    requests_->setSelectionBehavior(QAbstractItemView::SelectRows);
    requests_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    requests_->setAlternatingRowColors(true);
    requests_->verticalHeader()->hide();
    requests_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    requests_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    auto* tablePanel = new QWidget(this);
    auto* tableLayout = new QVBoxLayout(tablePanel);
    tableLayout->setContentsMargins(0, 0, 0, 0);
    tableLayout->addWidget(counts_);
    tableLayout->addWidget(requests_, 1);

    log_->setReadOnly(true);
    log_->setMaximumBlockCount(300);
    log_->setAccessibleName(tr("Worker event log"));
    auto* sidebar = new QWidget(this);
    sidebar->setMinimumWidth(315);
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    auto* benchmarkHeader = new QHBoxLayout;
    benchmarkHeader->addWidget(new QLabel(tr("Scheduling comparison"), sidebar), 1);
    benchmarkHeader->addWidget(compare_);
    sideLayout->addLayout(benchmarkHeader);
    sideLayout->addWidget(chart_);
    sideLayout->addWidget(new QLabel(tr("Event log"), sidebar));
    sideLayout->addWidget(log_, 1);

    auto* panels = new QSplitter(this);
    panels->setChildrenCollapsible(false);
    panels->addWidget(tablePanel);
    panels->addWidget(sidebar);
    panels->setStretchFactor(0, 2);
    panels->setStretchFactor(1, 1);
    panels->setSizes({780, 370});
    layout->addWidget(panels, 1);

    connect(register_, &QPushButton::clicked, this, [this] { submit(1); });
    connect(student_, &QLineEdit::returnPressed, this, [this] { submit(1); });
    connect(batch_, &QPushButton::clicked, this, [this] { submit(batchSize_->value()); });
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
    if (process_.start()) {
        workerPid_ = process_.pid();
        pid_->setText(QString::number(workerPid_));
        log(tr("Started worker PID %1. IPC directory: %2").arg(workerPid_).arg(process_.fifoDirectory()));
    } else {
        pid_->setText(tr("Unavailable"));
    }
}

void PortalTab::setRunning(bool running)
{
    register_->setEnabled(running);
    batch_->setEnabled(running);
    compare_->setEnabled(running);
    refresh_->setEnabled(running);
    policy_->setEnabled(running);
}

void PortalTab::submit(int count)
{
    if (!workerReady_) {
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
        const ipc::Message request{ipc::MessageType::RegistrationRequest, ipc::ValidationStatus::Pending,
                                   ipc::AllocationStatus::Pending, nextRequest_++, studentId, courseId};
        const int row = requests_->rowCount();
        requests_->insertRow(row);
        rows_.emplace(request.requestId, row);
        requests_->setItem(row, 0, new QTableWidgetItem(amount(request.requestId)));
        requests_->setItem(row, 1, new QTableWidgetItem(amount(studentId)));
        requests_->setItem(row, 2, new QTableWidgetItem(course_->currentText().section(QStringLiteral(" · "), 0, 0)));
        requests_->setItem(row, 3, new QTableWidgetItem);
        requests_->setItem(row, 4, new QTableWidgetItem(QStringLiteral("—")));
        requests_->setItem(row, 5, new QTableWidgetItem(QStringLiteral("—")));
        setStatus(request.requestId, RequestState::Queued);

        const auto frame = ipc::encode(request);
        if (!frame || !process_.submit(*frame)) {
            setStatus(request.requestId, RequestState::Interrupted);
            break;
        }
        ++submitted;
    }
    if (submitted > 0) {
        log(tr("Submitted %n registration request(s).", nullptr, submitted));
        requests_->scrollToBottom();
    }
}

void PortalTab::receive(const ipc::Frame& frame)
{
    if (const auto result = ipc::decode(frame);
        result && result->type == ipc::MessageType::AllocationResult) {
        RequestState state = RequestState::Rejected;
        QString outcome = tr("timetable clash");
        if (result->allocation == ipc::AllocationStatus::Allocated) {
            state = RequestState::Completed;
            outcome = tr("seat allocated");
        } else if (result->allocation == ipc::AllocationStatus::Waitlisted) {
            state = RequestState::Waiting;
            outcome = tr("added to waiting list");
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
            if (event->detail == static_cast<std::uint8_t>(Policy::Sjf)) {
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

void PortalTab::setStatus(std::uint64_t requestId, RequestState state)
{
    const auto row = rows_.find(requestId);
    if (row == rows_.end()) {
        return;
    }
    const std::array<QString, 7> names{
        tr("Queued"), tr("Pending integration"), tr("Awaiting allocation"),
        tr("Completed"), tr("Rejected"), tr("Waiting list"), tr("Interrupted")
    };
    auto* item = requests_->item(row->second, 3);
    const auto previous = item->data(Qt::UserRole);
    if (previous.isValid()) {
        --totals_[previous.toInt()];
    }
    ++totals_[static_cast<std::size_t>(state)];
    item->setData(Qt::UserRole, static_cast<int>(state));
    item->setText(names[static_cast<std::size_t>(state)]);
    updateCounts();
}

void PortalTab::updateCounts()
{
    counts_->setText(tr("Pending %1   Completed %2   Rejected %3   Waiting %4   Interrupted %5")
        .arg(totals_[0] + totals_[1] + totals_[2]).arg(totals_[3]).arg(totals_[4])
        .arg(totals_[5]).arg(totals_[6]));
}

void PortalTab::stopped(int status)
{
    workerReady_ = false;
    setRunning(false);
    pid_->setText(tr("%1 (stopped)").arg(workerPid_));
    activity_->setText(tr("Stopped"));
    queue_->setText(QStringLiteral("—"));
    for (const auto& row : rows_) {
        const auto state = static_cast<RequestState>(requests_->item(row.second, 3)->data(Qt::UserRole).toInt());
        if (state == RequestState::Queued || state == RequestState::PendingIntegration
            || state == RequestState::AwaitingAllocation) {
            setStatus(row.first, RequestState::Interrupted);
        }
    }

    if (status >= 0 && WIFSIGNALED(status)) {
        log(tr("Worker terminated by signal %1 and was reaped.").arg(WTERMSIG(status)));
    } else if (status >= 0 && WIFEXITED(status)) {
        log(tr("Worker exited with code %1 and was reaped.").arg(WEXITSTATUS(status)));
    } else {
        log(tr("The worker is no longer running."));
    }
}

void PortalTab::log(const QString& message)
{
    log_->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))
                          + QStringLiteral("  ") + message);
}

} // namespace b18::portal
