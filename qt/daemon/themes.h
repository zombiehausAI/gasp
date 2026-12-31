#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace gasp {

// The 1.x themes: the built-in ones, then the user's ~/.gasp/themes/*.json.
QJsonArray themes(const QString &dataDir);
QJsonObject theme(const QString &dataDir, const QString &id); // "dark" if there is no such theme
// What the listener page needs beyond the theme's name: CSS variables, for custom themes only.
QJsonObject customVariables(const QJsonObject &theme);

} // namespace gasp
