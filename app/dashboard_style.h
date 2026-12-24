#pragma once

#include <QColor>
#include <QLabel>
#include <QVBoxLayout>

class QAbstractButton;
class QTableWidget;
class QTableWidgetItem;

namespace b18::app::ui {

inline const QColor ink("#172033");
inline const QColor muted("#64748B");
inline const QColor border("#E2E8F0");
inline const QColor blue("#2563EB");
inline const QColor seriesBlue("#5378B6");
inline const QColor seriesTeal("#508B82");

enum class Tone { Neutral, Info, Success, Warning, Error };

void applyTheme();
QVBoxLayout* pageLayout(QWidget* page);
QVBoxLayout* card(QWidget* parent);
QLabel* text(const QString& value, const char* role, QWidget* parent);
QLabel* metric(QBoxLayout& row, QWidget* parent, const QString& caption, Tone tone = Tone::Neutral);
void button(QAbstractButton* button, const char* variant);
void table(QTableWidget& table, const QStringList& headers, int stretchColumn, int statusColumn = -1);
void status(QTableWidgetItem* item, Tone tone);
void badge(QLabel* label, Tone tone);

} // namespace b18::app::ui
