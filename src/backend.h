#pragma once

// The service: watches for calls, records them (by itself, unless
// auto-record is off), and writes each one's transcript when it ends. It
// has no window; the bar panel and the CLI see it through state() and
// drive it through handle().

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTimer>

#include "callwatcher.h"
#include "library.h"
#include "transcript.h"

class Recorder;

class Backend : public QObject {
    Q_OBJECT

public:
    explicit Backend(const QString &settingsPath = {}, QObject *parent = nullptr);
    ~Backend() override;

    void start();

    // Everything the panel draws, as one JSON object.
    QJsonObject state() const;

    // One command from the panel or the CLI: {"cmd": "...", "args": {...}}.
    // Returns the reply's data, or sets *error.
    QJsonValue handle(const QString &cmd, const QJsonObject &args, QString *error);

    bool recording() const { return m_recorder != nullptr; }
    void quit();  // finishes a recording in progress, then quits

signals:
    // Something in state() changed. Levels change many times a second while
    // recording; that's levelsChanged, so listeners can pace themselves.
    void changed();
    void levelsChanged();

private:
    QString key() const;
    void loadSettings();
    void saveSettings();
    void setKey(const QString &key);
    QString engine() const;
    void setEngine(const QString &engine);
    void setAutoRecord(bool on);
    void startRecording(const QString &app);
    void stopRecording();
    void toggle();
    void rename(const QString &title);
    void refreshNames();
    void finished(const Session &s);
    void setProblem(const QString &kind, const QString &message);
    void loadRecent();
    void notify(const QString &title, const QString &body);
    QString transcriptText() const;
    void open(const QString &path);
    void exportAudio();

    QString m_settingsPath;
    QString m_key;
    QString m_engine;            // "openai", "superwhisper", or empty to pick
    bool m_autoRecord = false;
    CallWatcher m_watcher;
    Library m_library;
    Recorder *m_recorder = nullptr;
    QString m_followApp;     // the call a recording ends with, if any
    Session m_shown;         // the call the panel shows: this one, or the last
    qint64 m_startedAt = 0;  // when this recording began, for the panel's clock
    QString m_lastFile;
    QString m_problem, m_problemKind;
    QJsonArray m_recent;
    QTimer m_levels, m_names;
    bool m_quitting = false;
    bool m_exporting = false;
};
