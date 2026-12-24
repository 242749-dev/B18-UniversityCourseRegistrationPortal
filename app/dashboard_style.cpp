#include "dashboard_style.h"

#include <QAbstractButton>
#include <QApplication>
#include <QFile>
#include <QHeaderView>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <array>

static void initDashboardResources()
{
    Q_INIT_RESOURCE(dashboard_assets);
}

namespace b18::app::ui {
namespace {

constexpr int statusRole = Qt::UserRole + 3;
const std::array<const char*, 5> toneNames{"neutral", "info", "success", "warning", "error"};
const std::array<QColor, 5> foreground{QColor("#52647C"), QColor("#2454A2"), QColor("#15803D"),
                                      QColor("#B45309"), QColor("#B91C1C")};
const std::array<QColor, 5> background{QColor("#E9EEF5"), QColor("#EAF1FE"), QColor("#E9F5EE"),
                                      QColor("#FBF1E3"), QColor("#FCECEB")};

class StatusDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        if (!index.data(statusRole).isValid()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        auto cell = option;
        initStyleOption(&cell, index);
        const QString value = cell.text;
        cell.text.clear();
        cell.widget->style()->drawControl(QStyle::CE_ItemViewItem, &cell, painter, cell.widget);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        auto font = cell.font;
        font.setWeight(QFont::Medium);
        painter->setFont(font);
        const int width = qMin(option.rect.width() - 14, painter->fontMetrics().horizontalAdvance(value) + 24);
        if (width > 16) {
            const int tone = index.data(statusRole).toInt();
            const QRect pill(option.rect.left() + 7, option.rect.center().y() - 10, width, 22);
            painter->setPen(Qt::NoPen);
            painter->setBrush(background[tone]);
            painter->drawRoundedRect(pill, 6, 6);
            painter->setPen(foreground[tone]);
            painter->drawText(pill.adjusted(8, 0, -8, 0), Qt::AlignVCenter,
                              painter->fontMetrics().elidedText(value, Qt::ElideRight, width - 16));
        }
        painter->restore();
    }
};

} // namespace

void applyTheme()
{
    if (qApp->property("b18Theme").toBool()) {
        return;
    }
    initDashboardResources();
    qApp->setProperty("b18Theme", true);
    qApp->setStyle("Fusion");
    qApp->setFont(QFont("Ubuntu", 10));
    QFile stylesheet(QStringLiteral(":/dashboard/theme.qss"));
    if (stylesheet.open(QIODevice::ReadOnly)) {
        qApp->setStyleSheet(QString::fromUtf8(stylesheet.readAll()));
    }
}

QVBoxLayout* pageLayout(QWidget* page)
{
    applyTheme();
    page->setProperty("page", true);
    page->setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(22, 18, 22, 20);
    layout->setSpacing(12);
    return layout;
}

QVBoxLayout* card(QWidget* parent)
{
    auto* panel = new QWidget(parent);
    panel->setAttribute(Qt::WA_StyledBackground);
    panel->setProperty("card", true);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(13, 11, 13, 11);
    layout->setSpacing(7);
    return layout;
}

QLabel* text(const QString& value, const char* role, QWidget* parent)
{
    auto* label = new QLabel(value, parent);
    label->setProperty("role", role);
    return label;
}

QLabel* metric(QBoxLayout& row, QWidget* parent, const QString& caption, Tone tone)
{
    auto* box = card(parent);
    box->setSpacing(3);
    box->addWidget(text(caption, "muted", box->parentWidget()));
    auto* value = text(QStringLiteral("0"), "metric", box->parentWidget());
    value->setProperty("tone", toneNames[static_cast<int>(tone)]);
    box->addWidget(value);
    row.addWidget(box->parentWidget(), 1);
    return value;
}

void button(QAbstractButton* control, const char* variant)
{
    control->setProperty("variant", variant);
    control->setCursor(Qt::PointingHandCursor);
}

void table(QTableWidget& table, const QStringList& headers, int stretchColumn, int statusColumn)
{
    table.setColumnCount(headers.size());
    table.setHorizontalHeaderLabels(headers);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);
    table.setAlternatingRowColors(true);
    table.setShowGrid(false);
    table.setMinimumHeight(96);
    table.setTextElideMode(Qt::ElideRight);
    table.verticalHeader()->hide();
    table.verticalHeader()->setDefaultSectionSize(32);
    auto* header = table.horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setResizeContentsPrecision(24);
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    header->setSectionResizeMode(stretchColumn, QHeaderView::Stretch);
    if (statusColumn >= 0) {
        table.setItemDelegateForColumn(statusColumn, new StatusDelegate(&table));
    }
}

void status(QTableWidgetItem* item, Tone tone)
{
    item->setData(statusRole, static_cast<int>(tone));
}

void badge(QLabel* label, Tone tone)
{
    const auto* name = toneNames[static_cast<int>(tone)];
    if (label->property("tone").toString() != QString::fromLatin1(name)) {
        label->setProperty("badge", true);
        label->setProperty("tone", name);
        label->style()->unpolish(label);
        label->style()->polish(label);
    }
}

} // namespace b18::app::ui
