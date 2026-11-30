#include "callwatcher.h"

#include <QJsonDocument>
#include <QJsonObject>

CallWatcher::CallWatcher(QObject *parent) : QObject(parent) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &CallWatcher::poll);
}

void CallWatcher::start() {
    m_timer.start();
    poll();
}

// Scribe's own pw-record streams, and audio plumbing (filter chains,
// loopbacks) that has no app behind it, don't count.
static QString appOf(const QJsonObject &stream) {
    const auto p = stream["properties"].toObject();
    const QString binary = p["application.process.binary"].toString();
    if (binary.isEmpty() || binary == "pw-record" || binary == "scribe") return {};
    if (p["node.passive"].toString() == "true") return {};
    return binary;
}

QString CallWatcher::callingApp(const QJsonArray &sourceOutputs, const QJsonArray &sinkInputs) {
    QSet<QString> playing;
    for (const auto &s : sinkInputs) {
        const QString app = appOf(s.toObject());
        if (!app.isEmpty()) playing.insert(app);
    }
    for (const auto &s : sourceOutputs) {
        const QString app = appOf(s.toObject());
        if (!app.isEmpty() && playing.contains(app)) return app;
    }
    return {};
}

void CallWatcher::poll() {
    if (m_sources.state() != QProcess::NotRunning || m_sinks.state() != QProcess::NotRunning) return;
    m_sources.start("pactl", {"-f", "json", "list", "source-outputs"});
    m_sinks.start("pactl", {"-f", "json", "list", "sink-inputs"});
    if (!m_sources.waitForFinished(800) || !m_sinks.waitForFinished(800)) {
        m_sources.kill();
        m_sinks.kill();
        return;
    }
    const auto sources = QJsonDocument::fromJson(m_sources.readAllStandardOutput()).array();
    const auto sinks = QJsonDocument::fromJson(m_sinks.readAllStandardOutput()).array();
    observe(callingApp(sources, sinks));
}

void CallWatcher::observe(const QString &app) {
    if (m_app.isEmpty()) {
        if (app.isEmpty()) { m_streak = 0; return; }
        m_streak = app == m_candidate ? m_streak + 1 : 1;
        m_candidate = app;
        if (m_streak >= startAfter) {
            m_app = app;
            m_streak = 0;
            emit started(m_app);
        }
    } else {
        if (app == m_app) { m_streak = 0; return; }
        if (++m_streak >= endAfter) {
            const QString was = m_app;
            m_app.clear();
            m_candidate.clear();
            m_streak = 0;
            emit ended(was);
        }
    }
}
