#include "registration_surge.h"

#include "clash_tab.h"
#include "course_catalog.h"
#include "dashboard_chart.h"
#include "portal_tab.h"
#include "seat_tab.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace b18::app {

class PauseComparison : public QWidget {
public:
    explicit PauseComparison(QWidget* parent) : QWidget(parent)
    {
        setMinimumHeight(115);
        setAccessibleName(tr("Measured total throughput with and without a pause"));
    }

    void setRuns(int count, double regularSeconds, double pausedSeconds, double regularRate, double pausedRate)
    {
        count_ = count;
        elapsed_ = {regularSeconds, pausedSeconds};
        rates_ = {regularRate, pausedRate};
        if (count > 0) {
            setAccessibleDescription(tr("%1 requests per run. Without pause: %2 seconds, %3 requests/s. "
                                        "With pause: %4 seconds, %5 requests/s.")
                .arg(count).arg(regularSeconds, 0, 'f', 2).arg(regularRate, 0, 'f', 2)
                .arg(pausedSeconds, 0, 'f', 2).arg(pausedRate, 0, 'f', 2));
        } else {
            setAccessibleDescription({});
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ui::preparePlot(painter);
        if (!count_) {
            painter.setPen(ui::muted);
            painter.drawText(rect().adjusted(8, 6, -8, -6), Qt::AlignCenter | Qt::TextWordWrap,
                             tr("Complete two runs with the same request count."));
            return;
        }

        const double ceiling = ui::axisMaximum(std::max(rates_[0], rates_[1]));
        const int span = qMax(1, width() - 8);
        const int step = qMin(56, (height() - 19) / 2);
        const std::array<QColor, 2> colors{ui::seriesBlue, ui::seriesTeal};
        const std::array<QString, 2> captions{tr("Without pause"), tr("With pause")};
        for (int i = 0; i < 2; ++i) {
            const int top = i * step;
            ui::legend(painter, 4, top + 14, captions[i], colors[i]);
            painter.setPen(ui::ink);
            painter.drawText(QRect(0, top, width() - 4, 19), Qt::AlignRight | Qt::AlignVCenter,
                             tr("%1 req/s  ·  %2 s").arg(rates_[i], 0, 'f', 1).arg(elapsed_[i], 0, 'f', 2));
            for (int tick = 0; tick <= 4; ++tick) {
                const int x = 4 + span * tick / 4;
                painter.setPen(ui::border);
                painter.drawLine(x, top + 23, x, top + 41);
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors[i]);
            painter.drawRoundedRect(QRect(4, top + 27, static_cast<int>(span * rates_[i] / ceiling), 9), 3, 3);
        }
        painter.setPen(ui::muted);
        painter.drawText(QRect(4, 2 * step, width() - 8, 16), Qt::AlignLeft, QStringLiteral("0"));
        painter.drawText(QRect(4, 2 * step, width() - 8, 16), Qt::AlignRight,
                         tr("%1 requests/s").arg(ceiling));
    }

private:
    int count_ = 0;
    std::array<double, 2> elapsed_{};
    std::array<double, 2> rates_{};
};

RegistrationSurge::RegistrationSurge(portal::PortalTab& portal, seat::SeatTab& seat,
                                     clash::ClashTab& clash, WorkerGroup& workers, QWidget* parent)
    : QWidget(parent), portal_(portal), workers_(workers), count_(new QSpinBox(this)),
      start_(new QPushButton(tr("Start surge"), this)), pause_(new QPushButton(tr("Pause workers"), this)),
      resume_(new QPushButton(tr("Resume workers"), this)), stop_(new QPushButton(tr("Stop generating requests"), this)),
      progress_(new QLabel(this)), timing_(new QLabel(this)), groupStatus_(new QLabel(this)), message_(new QLabel(this)),
      workerStatus_{new QLabel(this), new QLabel(this), new QLabel(this)}
{
    auto* layout = ui::pageLayout(this);
    auto* controls = ui::card(this);
    auto* controlRow = new QHBoxLayout;
    controlRow->setSpacing(7);
    auto* countLabel = ui::text(tr("&Requests"), "field", this);
    countLabel->setBuddy(count_);
    count_->setObjectName("surgeRequestCount");
    count_->setRange(1, 1000);
    count_->setValue(100);
    start_->setObjectName("surgeStart");
    pause_->setObjectName("surgePause");
    resume_->setObjectName("surgeResume");
    stop_->setObjectName("surgeStop");
    pause_->setText(tr("Pause"));
    resume_->setText(tr("Resume"));
    stop_->setText(tr("Stop generation"));
    ui::button(start_, "primary");
    ui::button(stop_, "danger");
    controlRow->addWidget(ui::text(tr("Workload controls"), "section", this), 1);
    controlRow->addWidget(countLabel);
    controlRow->addWidget(count_);
    controlRow->addWidget(start_);
    controlRow->addWidget(pause_);
    controlRow->addWidget(resume_);
    controlRow->addWidget(stop_);
    controls->addLayout(controlRow);
    message_->setWordWrap(true);
    message_->setProperty("role", "muted");
    message_->hide();
    controls->addWidget(message_);
    layout->addWidget(controls->parentWidget());

    auto* totals = new QHBoxLayout;
    totals->setSpacing(10);
    metrics_[0] = ui::metric(*totals, this, tr("Submitted"), ui::Tone::Info);
    metrics_[1] = ui::metric(*totals, this, tr("In flight"), ui::Tone::Warning);
    metrics_[2] = ui::metric(*totals, this, tr("Resolved"), ui::Tone::Success);
    metrics_[3] = ui::metric(*totals, this, tr("Interrupted"), ui::Tone::Error);
    metrics_[4] = ui::metric(*totals, this, tr("Latest rate · req/s"));
    layout->addLayout(totals);
    progress_->setObjectName("surgeProgress");
    progress_->hide();

    auto* graphs = new QHBoxLayout;
    graphs->setSpacing(12);
    auto* throughputCard = ui::card(this);
    throughputCard->addWidget(ui::text(tr("Live throughput"), "section", this));
    throughput_ = new ui::TrendChart(tr("Resolved"), tr("requests/s"), ui::seriesBlue, this);
    throughputCard->addWidget(throughput_, 1);
    graphs->addWidget(throughputCard->parentWidget(), 1);
    auto* backlogCard = ui::card(this);
    backlogCard->addWidget(ui::text(tr("Live backlog"), "section", this));
    backlog_ = new ui::TrendChart(tr("In flight"), tr("requests"), ui::seriesTeal, this, true);
    backlogCard->addWidget(backlog_, 1);
    graphs->addWidget(backlogCard->parentWidget(), 1);
    layout->addLayout(graphs, 1);

    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(0, 0, 0, 0);
    bottom->setSpacing(12);
    auto* processes = ui::card(this);
    auto* processTitle = new QHBoxLayout;
    processTitle->addWidget(ui::text(tr("Worker processes"), "section", this), 1);
    processTitle->addWidget(ui::text(tr("Process group"), "muted", this));
    groupStatus_->setObjectName("surgeGroupId");
    processTitle->addWidget(groupStatus_);
    processes->addLayout(processTitle);
    auto* rows = new QGridLayout;
    rows->setHorizontalSpacing(11);
    rows->setVerticalSpacing(7);
    rows->addWidget(ui::text(tr("Worker"), "muted", this), 0, 0);
    rows->addWidget(ui::text(tr("PID"), "muted", this), 0, 1);
    rows->addWidget(ui::text(tr("Status"), "muted", this), 0, 2);
    const std::array<QString, 3> names{tr("Student Portal"), tr("Seat Allocator"), tr("Timetable Clash Checker")};
    for (int i = 0; i < static_cast<int>(names.size()); ++i) {
        rows->addWidget(ui::text(names[i], "field", this), i + 1, 0);
        workerPids_[i] = ui::text({}, "muted", this);
        rows->addWidget(workerPids_[i], i + 1, 1);
        rows->addWidget(workerStatus_[i], i + 1, 2, Qt::AlignLeft);
    }
    rows->setColumnStretch(0, 1);
    processes->addLayout(rows);
    processes->addStretch();
    bottom->addWidget(processes->parentWidget(), 1);

    auto* comparisons = ui::card(this);
    comparisons->addWidget(ui::text(tr("With vs without pause"), "section", this));
    comparisonGuide_ = ui::text(tr("Use Pause and Resume during one run. Wall time includes the pause."), "muted", this);
    comparisonGuide_->setWordWrap(true);
    comparisons->addWidget(comparisonGuide_);
    comparison_ = new PauseComparison(this);
    comparison_->setObjectName("surgePauseComparison");
    comparisons->addWidget(comparison_, 1);
    bottom->addWidget(comparisons->parentWidget(), 1);
    auto* summary = new QWidget(this);
    summary->setLayout(bottom);
    summary->setMaximumHeight(250);
    layout->addWidget(summary, 1);

    timing_->setObjectName(QStringLiteral("surgeAllocationTiming"));
    timing_->setWordWrap(true);
    timing_->setProperty("role", "muted");
    controls->addWidget(timing_);
    auto* metrics = new AllocationMetricsView(this);
    auto* validation = new ValidationMetricsView(this);
    auto* sessionPanel = new QWidget(this);
    auto* liveMetrics = new QHBoxLayout(sessionPanel);
    liveMetrics->setContentsMargins(0, 0, 0, 0);
    liveMetrics->addWidget(metrics, 1);
    liveMetrics->addWidget(validation, 1);
    auto* metricsToggle = new QPushButton(tr("Live metrics"), this);
    metricsToggle->setCheckable(true);
    processTitle->addWidget(metricsToggle);
    connect(metricsToggle, &QPushButton::toggled, sessionPanel, &QWidget::setVisible);
    sessionPanel->hide();
    layout->addWidget(sessionPanel);
    connect(&clash, &clash::ClashTab::validationMeasured, validation, &ValidationMetricsView::addSample);
    connect(&seat, &seat::SeatTab::allocationMeasured, metrics, &AllocationMetricsView::addSample);
    connect(&seat, &seat::SeatTab::allocationMeasured, this, &RegistrationSurge::updateTiming);

    generator_.setInterval(10);
    connect(&generator_, &QTimer::timeout, this, &RegistrationSurge::generate);
    sampler_.setInterval(500);
    connect(&sampler_, &QTimer::timeout, this, &RegistrationSurge::sample);
    connect(start_, &QPushButton::clicked, this, [this] {
        requested_ = count_->value();
        submitted_ = resolved_ = interrupted_ = 0;
        startedAt_ = Clock::now();
        finishedAt_.reset();
        pausedAt_.reset();
        pausedTime_ = {};
        message_->clear();
        elapsed_.start();
        lastSampleMs_ = 0;
        lastResolved_ = 0;
        pausedRun_ = workers_.paused();
        throughput_->clear();
        backlog_->clear();
        metrics_[4]->setText(QStringLiteral("0.0"));
        throughput_->add(0, 0);
        backlog_->add(0, 0);
        sampler_.start();
        generator_.start();
        updateControls();
    });
    connect(stop_, &QPushButton::clicked, this, [this] {
        generator_.stop();
        message_->setText(tr("Generation stopped. Submitted requests will finish when the workers run."));
        updateControls();
    });
    connect(pause_, &QPushButton::clicked, this, [this] { setPaused(true); });
    connect(resume_, &QPushButton::clicked, this, [this] { setPaused(false); });
    connect(&workers_, &WorkerGroup::changed, this, [this] {
        if (!workers_.healthy()) {
            if (generator_.isActive() || !pending_.isEmpty()) {
                message_->setText(tr("A worker stopped. Restart the portal to submit more requests."));
            }
            generator_.stop();
        }
        updateControls();
    });
    connect(&portal_, &portal::PortalTab::registrationAvailabilityChanged, this, &RegistrationSurge::updateControls);
    connect(&portal_, &portal::PortalTab::registrationFinished, this, [this](qulonglong id, bool interrupted) {
        if (pending_.remove(id)) {
            if (interrupted) {
                ++interrupted_;
            } else {
                ++resolved_;
            }
            updateControls();
        }
    });
    updateControls();
}

void RegistrationSurge::generate()
{
    // Submit several requests per event-loop turn so the pipeline has work
    // in flight concurrently while Qt can still service input and IPC.
    constexpr int perTick = 16;
    for (int index = 0; index < perTick && submitted_ < requested_; ++index) {
        const auto course = courses[submitted_ % courses.size()].id;
        const auto id = portal_.submitRegistration(nextStudent_++, course);
        if (!id) {
            generator_.stop();
            message_->setText(tr("Registration is unavailable. Generation stopped."));
            break;
        }
        pending_.insert(id);
        ++submitted_;
    }
    if (submitted_ == requested_) {
        generator_.stop();
    }
    updateControls();
}

void RegistrationSurge::setPaused(bool paused)
{
    if (workers_.setPaused(paused)) {
        if (paused && sampler_.isActive()) {
            pausedRun_ = true;
        }
        message_->clear();
    } else {
        message_->setText(tr("Could not verify and signal the worker group."));
    }
    updateControls();
}

void RegistrationSurge::finishSubmitting()
{
    closing_ = true;
    generator_.stop();
    message_->setText(tr("Finishing submitted requests before closing."));
    updateControls();
}

void RegistrationSurge::updateControls()
{
    const bool available = !closing_ && workers_.healthy() && portal_.canRegister();
    const bool idle = !generator_.isActive() && pending_.isEmpty();
    if (startedAt_ && !finishedAt_) {
        const auto now = Clock::now();
        if (workers_.paused() && !pausedAt_) {
            pausedAt_ = now;
        } else if (!workers_.paused() && pausedAt_) {
            pausedTime_ += now - *pausedAt_;
            pausedAt_.reset();
        }
        if (idle) {
            finishedAt_ = now;
        }
    }
    updateTiming();
    start_->setEnabled(available && idle);
    count_->setEnabled(available && idle);
    stop_->setEnabled(!closing_ && generator_.isActive());
    const bool anyPaused = std::any_of(workers_.members().begin(), workers_.members().end(), [](const auto& member) {
        return member.state == WorkerState::Paused;
    });
    pause_->setEnabled(available && !workers_.paused() && workers_.settled());
    resume_->setEnabled(available && (workers_.paused() || anyPaused));
    if (idle && sampler_.isActive()) {
        finishRun();
    }
    message_->setVisible(!message_->text().isEmpty());
    metrics_[0]->setText(tr("%1 / %2").arg(submitted_).arg(requested_));
    metrics_[1]->setNum(pending_.size());
    metrics_[2]->setNum(resolved_);
    metrics_[3]->setNum(interrupted_);
    progress_->setText(tr("Submitted %1 / %2   In flight %3   Resolved %4   Interrupted %5")
        .arg(submitted_).arg(requested_).arg(pending_.size()).arg(resolved_).arg(interrupted_));
    groupStatus_->setText(workers_.id() > 0 ? QString::number(workers_.id()) : tr("Unavailable"));
    const std::array<QString, 5> names{tr("Unavailable"), tr("Starting"), tr("Running"), tr("Paused"), tr("Exited")};
    for (std::size_t index = 0; index < workerStatus_.size(); ++index) {
        const auto& member = workers_.members()[index];
        const auto& state = names[static_cast<int>(member.state)];
        workerPids_[index]->setText(member.pid > 0 ? QString::number(member.pid) : QStringLiteral("—"));
        workerStatus_[index]->setText(state);
        using ui::Tone;
        const std::array<Tone, 5> tones{Tone::Neutral, Tone::Info, Tone::Success, Tone::Warning, Tone::Error};
        ui::badge(workerStatus_[index], tones[static_cast<int>(member.state)]);
    }
}

void RegistrationSurge::sample()
{
    const qint64 now = elapsed_.elapsed();
    if (now <= lastSampleMs_) {
        return;
    }
    const double rate = (resolved_ - lastResolved_) * 1000.0 / (now - lastSampleMs_);
    throughput_->add(now / 1000.0, rate);
    backlog_->add(now / 1000.0, pending_.size());
    metrics_[4]->setText(QString::number(rate, 'f', 1));
    lastSampleMs_ = now;
    lastResolved_ = resolved_;
}

void RegistrationSurge::finishRun()
{
    sample();
    sampler_.stop();
    if (requested_ == 0 || resolved_ != requested_ || interrupted_ || closing_) {
        return;
    }
    const double seconds = std::max<qint64>(1, elapsed_.elapsed()) / 1000.0;
    auto& runs = comparisons_[requested_];
    runs[pausedRun_ ? 1 : 0] = Run{seconds, resolved_ / seconds};
    if (!runs[0] || !runs[1]) {
        comparisonGuide_->setText(pausedRun_ ? tr("Paused run recorded. Repeat %1 requests without pausing.").arg(requested_)
                                            : tr("Baseline recorded. Repeat %1 requests and pause once.").arg(requested_));
        comparison_->setRuns(0, 0, 0, 0, 0);
        return;
    }
    comparisonGuide_->setText(tr("%1 requests per run · elapsed time includes any pause").arg(requested_));
    comparison_->setRuns(requested_, runs[0]->seconds, runs[1]->seconds, runs[0]->rate, runs[1]->rate);
}

RegistrationSurge::Timing RegistrationSurge::timing() const
{
    if (!startedAt_) {
        return {};
    }
    const auto end = finishedAt_.value_or(Clock::now());
    const auto elapsed = end - *startedAt_;
    const auto paused = pausedTime_ + (pausedAt_ ? end - *pausedAt_ : Clock::duration{});
    return {std::chrono::duration<double>(elapsed).count(), std::chrono::duration<double>(elapsed - paused).count()};
}

void RegistrationSurge::updateTiming()
{
    if (!startedAt_) {
        return;
    }
    const auto [elapsed, active] = timing();
    const auto number = [](double value) { return QString::number(value, 'f', 2); };
    timing_->setText(tr("Surge elapsed %1 s   Active %2 s   %3 resolved/s elapsed   %4 resolved/s active")
        .arg(number(elapsed), number(active), number(elapsed > 0 ? resolved_ / elapsed : 0),
             number(active > 0 ? resolved_ / active : 0)));
}

} // namespace b18::app
