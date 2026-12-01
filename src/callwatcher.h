#pragma once

// Notices calls in any app. A call is an app that has the microphone open
// and is playing sound at the same time. That holds for Meet, WhatsApp,
// Zoom and the rest, wherever the call sits (a tab, a side panel, its own
// window), and it doesn't fire for dictation or a voice note, which use the
// mic without playing anything.
//
// An open output stream isn't sound: a page that shows a level meter for the
// mic (a voice assistant, a recorder) has one that plays silence. So a call
// begins only once the app has been heard, for longer than a chime. After
// that a call may be as quiet as it likes.
//
// It asks PipeWire (through pactl) once a second. A call counts after a few
// seconds, so blips don't, and ends after a few seconds without one.

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTimer>

class CallWatcher : public QObject {
    Q_OBJECT

public:
    explicit CallWatcher(QObject *parent = nullptr);

    void start();
    QString app() const { return m_app; }      // the binary, e.g. "chromium"
    bool active() const { return !m_app.isEmpty(); }

    // From pactl's JSON for source-outputs and sink-inputs: the binaries of
    // the apps that are both listening and playing. There can be several, a
    // voice assistant in one and a call in another.
    static QStringList callingApps(const QJsonArray &sourceOutputs, const QJsonArray &sinkInputs);
    // Which of them to go by: the call that's on, else one that's been
    // heard, else any.
    static QString pick(const QStringList &apps, const QString &current, const QSet<QString> &heard);

    // Ticks a call needs to start and to end. Tests shorten them.
    int startAfter = 3;
    int endAfter = 4;

    // Sound the app has to make, in seconds, before it counts as a call.
    double enoughSound = 1.0;

    // The streams an app plays through, by PipeWire serial.
    static QSet<QString> streamsOf(const QJsonArray &sinkInputs, const QString &app);
    // Seconds of the audio (16 kHz mono floats) that are louder than silence.
    static double soundIn(const QByteArray &samples);

    // Applies one poll's result; public so tests can drive it.
    void observe(const QString &app, bool heard = true);

signals:
    void started(const QString &app);
    void ended(const QString &app);

private:
    void poll();
    void listen(const QHash<QString, QString> &streams);   // serial to app

    QTimer m_timer;
    QProcess m_sources, m_sinks;
    // Listening for an app's sound while it might be starting a call.
    struct Probe { QProcess *process; QString app; QByteArray rest; };
    QHash<QString, Probe> m_probes;
    QHash<QString, double> m_sound;   // seconds, by app
    QString m_app;
    QString m_candidate;
    int m_streak = 0;
};
