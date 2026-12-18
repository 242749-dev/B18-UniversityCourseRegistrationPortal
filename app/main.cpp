#include <QApplication>
#include <QLabel>
#include <QMainWindow>
#include <QString>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {

void addModuleTab(QTabWidget& tabs, const QString& name, const QString& description)
{
    auto* page = new QWidget(&tabs);
    auto* layout = new QVBoxLayout(page);
    auto* label = new QLabel(description, page);
    label->setWordWrap(true);
    layout->addWidget(label);
    layout->addStretch();
    tabs.addTab(page, name);
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QMainWindow window;
    window.setWindowTitle(QStringLiteral("B18 University Course Registration Portal"));
    window.resize(800, 480);

    auto* tabs = new QTabWidget(&window);
    addModuleTab(*tabs, QStringLiteral("Student Portal"),
                 QStringLiteral("Registration request queue · FCFS and SJF"));
    addModuleTab(*tabs, QStringLiteral("Seat Allocator"),
                 QStringLiteral("Seat allocation and waiting lists · Priority and Round Robin"));
    addModuleTab(*tabs, QStringLiteral("Timetable Clash Checker"),
                 QStringLiteral("Timetable conflict validation · FIFO and LRU"));
    window.setCentralWidget(tabs);
    window.show();

    if (application.arguments().contains(QStringLiteral("--smoke-test"))) {
        QTimer::singleShot(0, &window, [&application, &window, tabs] {
            if (!window.isVisible() || tabs->count() != 3) {
                application.exit(1);
                return;
            }
            for (int index = 0; index < tabs->count(); ++index) {
                tabs->setCurrentIndex(index);
                if (!tabs->currentWidget()->isVisible()) {
                    application.exit(1);
                    return;
                }
            }
            application.quit();
        });
    }

    return application.exec();
}
