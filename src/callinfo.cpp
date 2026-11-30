#include "callinfo.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

static QString prettyApp(const QString &binary) {
    static const QHash<QString, QString> known{
        {"chromium", "Chromium"}, {"chrome", "Chrome"}, {"google-chrome", "Chrome"}, {"brave", "Brave"},
        {"firefox", "Firefox"}, {"zoom", "Zoom"}, {"slack", "Slack"}, {"signal-desktop", "Signal"},
        {"telegram-desktop", "Telegram"}, {"discord", "Discord"}, {"teams", "Teams"}};
    if (known.contains(binary)) return known.value(binary);
    return binary.isEmpty() ? QString() : binary.left(1).toUpper() + binary.mid(1);
}

// Chromium wraps right-to-left titles in direction marks and ends every
// title with " - Chromium".
static QString cleanTitle(QString t) {
    t.remove(QRegularExpression(R"([\x{200e}\x{200f}\x{202a}-\x{202e}\x{2066}-\x{2069}])"));
    t.remove(QRegularExpression(R"(\s+[-–]\s+(Chromium|Google Chrome|Brave|Mozilla Firefox)$)"));
    return t.trimmed();
}

static bool sameApp(const QString &windowClass, const QString &binary) {
    const QString c = windowClass.toLower();
    return c == binary || c.startsWith(binary) || binary.startsWith(c)
        || (binary.contains("chrom") && c.contains("chrom"));
}

CallInfo CallInfo::fromWindows(const QJsonArray &clients, const QString &binary) {
    static const QRegularExpression meet(R"(^Meet\s*[-–:]\s*(.+)$)");
    static const QRegularExpression code(R"(^[a-z]{3}-[a-z]{4}-[a-z]{3}$)");
    CallInfo whatsapp;
    for (const auto &c : clients) {
        const auto o = c.toObject();
        if (!sameApp(o["class"].toString(), binary)) continue;
        const QString title = cleanTitle(o["title"].toString());
        const auto m = meet.match(title);
        if (m.hasMatch()) {
            const QString name = m.captured(1).trimmed();
            return {code.match(name).hasMatch() ? QString() : name, "Google Meet"};
        }
        if (title.contains("WhatsApp")) whatsapp = {{}, "WhatsApp"};
    }
    if (!whatsapp.app.isEmpty()) return whatsapp;
    return {{}, prettyApp(binary)};
}

CallInfo CallInfo::current(const QString &binary) {
    QProcess p;
    p.start("hyprctl", {"clients", "-j"});
    if (!p.waitForFinished(1000)) { p.kill(); return {{}, prettyApp(binary)}; }
    return fromWindows(QJsonDocument::fromJson(p.readAllStandardOutput()).array(), binary);
}
