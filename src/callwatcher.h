#pragma once

// Notices calls in any app. A call is an app that has the microphone open
// and is playing sound at the same time. That holds for Meet, WhatsApp,
// Zoom and the rest, wherever the call sits (a tab, a side panel, its own
// window), and it doesn't fire for dictation or a voice note, which use the
// mic without playing anything.
//
// It asks PipeWire (through pactl) once a second. A call counts after a few
// seconds, so blips don't, and ends after a few seconds without one.

#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QTimer>

class CallWatcher : public QObject {
    Q_OBJECT

public:
    explicit CallWatcher(QObject *parent = nullptr);

    void start();
    QString app() const { return m_app; }      // the binary, e.g. "chromium"
    bool active() const { return !m_app.isEmpty(); }

    // From pactl's JSON for source-outputs and sink-inputs: the binary of an
    // app that is both listening and playing, or "" if none is.
    static QString callingApp(const QJsonArray &sourceOutputs, const QJsonArray &sinkInputs);

    // Ticks a call needs to start and to end. Tests shorten them.
    int startAfter = 3;
    int endAfter = 4;

    // Applies one poll's result; public so tests can drive it.
    void observe(const QString &app);

signals:
    void started(const QString &app);
    void ended(const QString &app);

private:
    void poll();

    QTimer m_timer;
    QProcess m_sources, m_sinks;
    QByteArray m_sourcesOut, m_sinksOut;
    QString m_app;
    QString m_candidate;
    int m_streak = 0;
};
