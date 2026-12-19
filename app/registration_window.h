#pragma once

#include "worker_group.h"

#include <QMainWindow>

namespace b18::clash { class ClashTab; }
namespace b18::seat { class SeatTab; }
namespace b18::portal { class PortalTab; }

namespace b18::app {

class RegistrationSurge;

class RegistrationWindow : public QMainWindow {
public:
    RegistrationWindow();
    ~RegistrationWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void finishClosing();

    WorkerGroup workers_;
    portal::PortalTab* portal_;
    seat::SeatTab* seat_;
    clash::ClashTab* clash_;
    RegistrationSurge* surge_;
    bool closing_ = false;
    bool drained_ = false;
};

} // namespace b18::app
