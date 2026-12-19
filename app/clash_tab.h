#pragma once

#include "portal_process.h"
#include <QWidget>

class QLabel;
class QTableWidget;

namespace b18::clash {

class ClashTab : public QWidget {
public:
    explicit ClashTab(const QString& directory, QWidget* parent = nullptr);
    void settle(const ipc::Frame& result) { process_.submit(result); }

private:
    void receive(const ipc::Frame& frame);

    app::WorkerProcess process_;
    QLabel *stats_, *activity_, *status_;
    QTableWidget* results_;
    QString conflict_;
};

} // namespace b18::clash
