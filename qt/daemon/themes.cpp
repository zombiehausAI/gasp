#include "themes.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>

namespace gasp {

namespace {

// The colours, in this order; the CSS variable each becomes follows.
constexpr const char *kColours[][2] = {
    {"accentColor", "--accent-color"}, {"bgDark", "--bg-dark"},          {"cardBg", "--card-bg"},
    {"cardBorder", "--card-border"},   {"cardBorderHover", "--card-border-hover"},
    {"headerBg", "--header-bg"},       {"headerBorder", "--header-border"}, {"inputBg", "--input-bg"},
    {"textBright", "--text-bright"},   {"textMuted", "--text-muted"},    {"textDim", "--text-dim"}};
constexpr int kCount = int(std::size(kColours));

struct BuiltIn {
    const char *id, *name, *icon;
    const char *colours[kCount];
};
constexpr BuiltIn kThemes[] = {
    {"dark", "Dark Studio", "🌙", {"#00d2ff", "#0d0f12", "#16181d", "#232730", "#313744", "#101216", "#1c1f26", "#101216", "#ffffff", "#8c93a4", "#5c6374"}},
    {"goth", "Goth", "🦇", {"#e11d48", "#050608", "#0b0d11", "#1d212b", "#2e3442", "#08090d", "#171a22", "#08090d", "#f8fafc", "#94a3b8", "#64748b"}},
    {"pink", "Pink", "💖", {"#ec4899", "#130a17", "#1e0f23", "#3b1c44", "#582966", "#170c1b", "#34183d", "#160b1b", "#ffffff", "#f472b6", "#a855f7"}},
    {"flowers", "Flowers", "🌸", {"#10b981", "#09130e", "#111f18", "#213a2e", "#2f5442", "#0c1812", "#1d3228", "#0e1914", "#f0fdf4", "#86efac", "#4ade80"}},
    {"light", "Light", "☀️", {"#0284c7", "#eef1f6", "#ffffff", "#d5dbe5", "#94a3b8", "#f8fafc", "#d5dbe5", "#f1f5f9", "#0f172a", "#334155", "#64748b"}},
    {"rock", "Rock & Roll", "🎸", {"#ea580c", "#120d09", "#1c140e", "#3b281b", "#583b27", "#16100b", "#2e1d13", "#150f09", "#fef3c7", "#fbbf24", "#d97706"}},
    {"synthwave", "Synthwave 80s", "🌆", {"#f43f5e", "#0d041a", "#170b2e", "#3a1766", "#5d23a6", "#120724", "#2a0f4d", "#140827", "#ffffff", "#f0abfc", "#c084fc"}},
    {"cyberpunk", "Cyberpunk", "⚡", {"#facc15", "#07090e", "#0e121a", "#1e2636", "#334155", "#0a0d13", "#19202c", "#0b0e15", "#fef08a", "#cbd5e1", "#64748b"}},
    {"space", "Midnight Nebula", "🌌", {"#8b5cf6", "#040714", "#0b1026", "#1c2752", "#2f4082", "#070c1e", "#172044", "#090e22", "#f8fafc", "#a5b4fc", "#6366f1"}},
    {"lofi", "Lo-Fi Cafe", "☕", {"#f97316", "#140e0a", "#201712", "#3e2b20", "#593e2e", "#19120d", "#322319", "#1a130e", "#fffbeb", "#fed7aa", "#d97706"}},
    {"ocean", "Ocean Deep", "🌊", {"#06b6d4", "#030c17", "#07172b", "#113259", "#194a82", "#051121", "#0d2745", "#061424", "#f0fdfa", "#67e8f9", "#06b6d4"}}};

} // namespace

QJsonArray themes(const QString &dataDir) {
    QJsonArray out;
    QStringList seen;
    for (const BuiltIn &source : kThemes) {
        QJsonObject item{{"id", source.id}, {"name", source.name}, {"icon", QString::fromUtf8(source.icon)}, {"custom", false}};
        for (int i = 0; i < kCount; ++i)
            item.insert(kColours[i][0], source.colours[i]);
        out.append(item);
        seen.append(source.id);
    }
    static const QRegularExpression colour(QStringLiteral("^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$"));
    const QDir dir(dataDir + "/themes");
    for (const QString &name : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile file(dir.filePath(name));
        if (file.size() > 64 * 1024 || !file.open(QIODevice::ReadOnly) || out.size() >= 100)
            continue;
        const QJsonObject source = QJsonDocument::fromJson(file.readAll()).object();
        const QString id = source.value("id").toString();
        // 1.x lets the first theme with an id win.
        if (id.isEmpty() || id.size() > 64 || source.value("name").toString().isEmpty() || seen.contains(id))
            continue;
        QJsonObject item{{"id", id}, {"name", source.value("name").toString().left(100)},
                         {"icon", source.value("icon").toString().left(8)}, {"custom", true},
                         {"cssVariables", source.value("cssVariables").toObject()},
                         {"accentGlow", source.value("accentGlow").toString()}};
        // The console takes colours it can read; anything else in the file only reaches the page.
        for (const auto &[key, variable] : kColours) {
            const QString value = source.value(QLatin1String(key)).toString();
            if (colour.match(value).hasMatch())
                item.insert(QLatin1String(key), value);
        }
        out.append(item);
        seen.append(id);
    }
    return out;
}

QJsonObject theme(const QString &dataDir, const QString &id) {
    const QJsonArray all = themes(dataDir);
    for (const auto &entry : all) {
        if (entry.toObject().value("id").toString().compare(id, Qt::CaseInsensitive) == 0)
            return entry.toObject();
    }
    return all.first().toObject();
}

QJsonObject customVariables(const QJsonObject &theme) {
    if (!theme.value("custom").toBool())
        return {};
    QJsonObject out = theme.value("cssVariables").toObject();
    for (const auto &[key, variable] : kColours) {
        if (theme.contains(QLatin1String(key)))
            out.insert(QLatin1String(variable), theme.value(QLatin1String(key)));
    }
    if (!theme.value("accentGlow").toString().isEmpty())
        out.insert("--accent-glow", theme.value("accentGlow"));
    return out;
}

} // namespace gasp
