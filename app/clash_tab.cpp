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
      }, directory), stats_(new QLabel(this)), activity_(new QLabel(this)),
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
    auto* top = new QHBoxLayout;
    auto* schedule = new QTableWidget(this);
    for (auto* table : {schedule, results_}) {
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setAlternatingRowColors(true);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true);
    }
    schedule->setColumnCount(3);
    schedule->setHorizontalHeaderLabels({tr("Course"), tr("Day"), tr("Time")});
    for (std::size_t i = 0; i < meetings.size(); ++i) {
        const auto m = meetings[i];
        append(schedule, {name(courses[i].id), m.day == 1 ? tr("Monday") : tr("Tuesday"),
                          timeOfDay(m.start) + " – " + timeOfDay(m.end)});
    }
    top->addWidget(schedule, 1);
    top->addWidget(new Chart(this), 1);
    layout->addLayout(top, 1);
    layout->addWidget(new QLabel(tr("Validation history"), this));
    results_->setObjectName("clashResults");
    results_->horizontalHeader()->setResizeContentsPrecision(24);
    results_->setColumnCount(4);
    results_->setHorizontalHeaderLabels({tr("Request"), tr("Student"), tr("Course"), tr("Validation")});
    layout->addWidget(results_, 1);
    layout->addWidget(status_);

    connect(policy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int p) {
        process_.submit(encodeControl({Type::SetPolicy, static_cast<std::uint8_t>(p)}));
    });
    connect(&process_, &app::WorkerProcess::frameReceived, this, &ClashTab::receive);
    connect(&process_, &app::WorkerProcess::channelError, status_, &QLabel::setText);
    connect(&process_, &app::WorkerProcess::exited, this, [this, pid, policy](int) {
        pid->setText(tr("Stopped"));
        policy->setEnabled(false);
        activity_->clear();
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
    if (auto msg = ipc::decode(frame); msg && msg->type == ipc::MessageType::ValidationResult) {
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
        emit validationProgress(event->first, event->second, event->third);
        break;
    case Type::SetPolicy:
        break;
    }
}

} // namespace b18::clash
