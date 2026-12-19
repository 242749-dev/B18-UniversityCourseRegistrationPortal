#include "registration_surge.h"

#include "clash_tab.h"
#include "course_catalog.h"
#include "portal_tab.h"
#include "seat_tab.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace b18::app {

RegistrationSurge::RegistrationSurge(portal::PortalTab& portal, seat::SeatTab& seat,
                                     clash::ClashTab& clash, WorkerGroup& workers, QWidget* parent)
    : QWidget(parent), portal_(portal), workers_(workers), count_(new QSpinBox(this)),
      start_(new QPushButton(tr("Start surge"), this)), pause_(new QPushButton(tr("Pause workers"), this)),
      resume_(new QPushButton(tr("Resume workers"), this)), stop_(new QPushButton(tr("Stop generating requests"), this)),
      progress_(new QLabel(this)), timing_(new QLabel(this)), groupStatus_(new QLabel(this)), message_(new QLabel(this)),
      workerStatus_{new QLabel(this), new QLabel(this), new QLabel(this)}
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 18, 22, 18);

    auto* controls = new QHBoxLayout;
    auto* countLabel = new QLabel(tr("&Requests"), this);
    countLabel->setBuddy(count_);
    count_->setObjectName(QStringLiteral("surgeRequestCount"));
    count_->setRange(1, 1000);
    count_->setValue(100);
    start_->setObjectName(QStringLiteral("surgeStart"));
    pause_->setObjectName(QStringLiteral("surgePause"));
    resume_->setObjectName(QStringLiteral("surgeResume"));
    stop_->setObjectName(QStringLiteral("surgeStop"));
    controls->addWidget(countLabel);
    controls->addWidget(count_);
    controls->addWidget(start_);
    controls->addWidget(stop_);
    controls->addStretch();
    controls->addWidget(pause_);
    controls->addWidget(resume_);
    layout->addLayout(controls);

    progress_->setObjectName(QStringLiteral("surgeProgress"));
    layout->addWidget(progress_);
    timing_->setObjectName(QStringLiteral("surgeAllocationTiming"));
    timing_->setWordWrap(true);
    layout->addWidget(timing_);
    auto* group = new QGroupBox(tr("Worker processes"), this);
    auto* status = new QFormLayout(group);
    groupStatus_->setObjectName(QStringLiteral("surgeGroupId"));
    status->addRow(tr("Process group ID"), groupStatus_);
    status->addRow(tr("Student Portal"), workerStatus_[0]);
    status->addRow(tr("Seat Allocator"), workerStatus_[1]);
    status->addRow(tr("Timetable Clash Checker"), workerStatus_[2]);
    layout->addWidget(group);
    message_->setWordWrap(true);
    layout->addWidget(message_);
    auto* metrics = new AllocationMetricsView(this);
    auto* validation = new ValidationMetricsView(this);
    auto* liveMetrics = new QHBoxLayout;
    liveMetrics->addWidget(metrics, 1);
    liveMetrics->addWidget(validation, 1);
    layout->addLayout(liveMetrics);
    layout->addStretch();
    connect(&clash, &clash::ClashTab::validationMeasured, validation, &ValidationMetricsView::addSample);
    connect(&seat, &seat::SeatTab::allocationMeasured, metrics, &AllocationMetricsView::addSample);
    connect(&seat, &seat::SeatTab::allocationMeasured, this, &RegistrationSurge::updateTiming);

    generator_.setInterval(10);
    connect(&generator_, &QTimer::timeout, this, &RegistrationSurge::generate);
    connect(start_, &QPushButton::clicked, this, [this] {
        requested_ = count_->value();
        submitted_ = resolved_ = interrupted_ = 0;
        startedAt_ = Clock::now();
        finishedAt_.reset();
        pausedAt_.reset();
        pausedTime_ = {};
        message_->clear();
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
        message_->clear();
    } else {
        message_->setText(tr("Could not verify and signal the worker group."));
    }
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
    progress_->setText(tr("Submitted %1 / %2   In flight %3   Resolved %4   Interrupted %5")
        .arg(submitted_).arg(requested_).arg(pending_.size()).arg(resolved_).arg(interrupted_));
    groupStatus_->setText(workers_.id() > 0 ? QString::number(workers_.id()) : tr("Unavailable"));
    const std::array<QString, 5> names{tr("Unavailable"), tr("Starting"), tr("Running"), tr("Paused"), tr("Exited")};
    for (std::size_t index = 0; index < workerStatus_.size(); ++index) {
        const auto& member = workers_.members()[index];
        const auto& state = names[static_cast<int>(member.state)];
        workerStatus_[index]->setText(member.pid > 0 ? tr("%1 · %2").arg(member.pid).arg(state) : state);
    }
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
