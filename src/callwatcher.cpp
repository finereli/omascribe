#include "callwatcher.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <cstring>

static const int RATE = 16000;
static const int WINDOW = RATE / 50;        // 20 ms
static const float SILENCE = 0.001f;        // -60 dB

CallWatcher::CallWatcher(QObject *parent) : QObject(parent) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &CallWatcher::poll);
}

void CallWatcher::start() {
    m_timer.start();
    poll();
}

// Omascribe's own pw-record streams, and audio plumbing (filter chains,
// loopbacks) that has no app behind it, don't count.
static QString appOf(const QJsonObject &stream) {
    const auto p = stream["properties"].toObject();
    const QString binary = p["application.process.binary"].toString();
    if (binary.isEmpty() || binary == "pw-record" || binary == "omascribe") return {};
    if (p["node.passive"].toString() == "true") return {};
    return binary;
}

QStringList CallWatcher::callingApps(const QJsonArray &sourceOutputs, const QJsonArray &sinkInputs) {
    QSet<QString> playing;
    for (const auto &s : sinkInputs) {
        const QString app = appOf(s.toObject());
        if (!app.isEmpty()) playing.insert(app);
    }
    QStringList out;
    for (const auto &s : sourceOutputs) {
        const QString app = appOf(s.toObject());
        if (!app.isEmpty() && playing.contains(app) && !out.contains(app)) out << app;
    }
    return out;
}

QString CallWatcher::pick(const QStringList &apps, const QString &current, const QSet<QString> &heard) {
    if (apps.contains(current)) return current;
    for (const QString &app : apps)
        if (heard.contains(app)) return app;
    return apps.value(0);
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
    const QStringList apps = callingApps(sources, sinks);
    // Once a call is on, there's nothing left to find out.
    QHash<QString, QString> streams;
    if (m_app.isEmpty())
        for (const QString &app : apps)
            for (const QString &serial : streamsOf(sinks, app)) streams.insert(serial, app);
    // An app that closed its mic or its sound starts over.
    for (const QString &app : m_sound.keys())
        if (!apps.contains(app) || !m_app.isEmpty()) m_sound.remove(app);
    listen(streams);

    QSet<QString> heard;
    for (auto it = m_sound.cbegin(); it != m_sound.cend(); ++it)
        if (it.value() >= enoughSound) heard.insert(it.key());
    const QString app = pick(apps, m_app, heard);
    observe(app, heard.contains(app));
}

QSet<QString> CallWatcher::streamsOf(const QJsonArray &sinkInputs, const QString &app) {
    QSet<QString> out;
    if (app.isEmpty()) return out;
    for (const auto &s : sinkInputs) {
        const auto o = s.toObject();
        const QString serial = o["properties"].toObject()["object.serial"].toVariant().toString();
        if (appOf(o) == app && !serial.isEmpty()) out.insert(serial);
    }
    return out;
}

double CallWatcher::soundIn(const QByteArray &samples) {
    const qsizetype n = samples.size() / qsizetype(sizeof(float));
    int loud = 0;
    for (qsizetype at = 0; at + WINDOW <= n; at += WINDOW) {
        float v[WINDOW];
        memcpy(v, samples.constData() + at * qsizetype(sizeof(float)), sizeof v);
        double sum = 0;
        for (float x : v) sum += double(x) * x;
        if (std::sqrt(sum / WINDOW) > SILENCE) loud++;
    }
    return double(loud) * WINDOW / RATE;
}

// Keeps one pw-record on each stream. What they hear is
// measured and dropped; nothing is kept.
void CallWatcher::listen(const QHash<QString, QString> &streams) {
    const auto running = m_probes.keys();
    for (const QString &serial : running) {
        // One that died is started again, or the call would never be heard.
        if (streams.contains(serial) && m_probes[serial].process->state() != QProcess::NotRunning) continue;
        QProcess *p = m_probes.take(serial).process;
        p->disconnect(this);
        connect(p, &QProcess::finished, p, &QObject::deleteLater);
        if (p->state() == QProcess::NotRunning) p->deleteLater();
        else p->terminate();
    }
    for (auto it = streams.cbegin(); it != streams.cend(); ++it) {
        const QString serial = it.key(), app = it.value();
        if (m_probes.contains(serial)) continue;
        auto *p = new QProcess(this);
        m_probes.insert(serial, {p, app, {}});
        connect(p, &QProcess::readyReadStandardOutput, this, [this, p, serial] {
            auto it = m_probes.find(serial);
            if (it == m_probes.end()) return;
            QByteArray data = it->rest + p->readAllStandardOutput();
            const qsizetype bytes = WINDOW * qsizetype(sizeof(float));
            const qsizetype whole = data.size() / bytes * bytes;
            it->rest = data.mid(whole);
            m_sound[it->app] += soundIn(data.left(whole));
        });
        // Without these two, it would move to the microphone when the stream
        // ends, and take your own voice for the app's.
        p->start("pw-record", {"--target", serial, "--raw", "--rate", QString::number(RATE), "--channels", "1",
                               "--format", "f32", "-P",
                               "{ node.name = omascribe-probe, node.dont-reconnect = true, node.dont-fallback = true }",
                               "-"});
    }
}

void CallWatcher::observe(const QString &app, bool heard) {
    if (m_app.isEmpty()) {
        if (app.isEmpty()) { m_streak = 0; return; }
        m_streak = app == m_candidate ? m_streak + 1 : 1;
        m_candidate = app;
        if (m_streak >= startAfter && heard) {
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
