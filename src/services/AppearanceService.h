#pragma once
#include "domain/Domain.h"
#include <QMap>
#include <variant>
class QSettings;
namespace lingya::AppearanceService
{
struct Preferences
{
    QString theme = "system";
    QMap<QString, QString> shortcuts;
    bool sproutVisible = true;
};
Preferences read(const QSettings &settings);
Preferences read();
std::variant<bool, AppError> write(QSettings &settings, const Preferences &preferences);
std::variant<bool, AppError> write(const Preferences &preferences);
std::variant<bool, AppError> setSproutVisible(bool visible);
QStringList recentColors(const QSettings &settings);
void rememberColor(QSettings &settings, const QString &value);
QString styleSheet(const QString &theme);
} // namespace lingya::AppearanceService
