#pragma once

// Records one call: both sides, cut into turns, transcribed as it goes.
//
// Everything about the call is saved as it happens, under
// ~/.local/share/scribe/calls/<id>/: session.json after every turn, and each
// side's audio as Opus. If Omascribe dies mid-call, the next start finishes the
// call from session.json and writes its transcript (see Library).

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <functional>
#include <memory>

#include "transcript.h"

class AudioSource;
class EchoCanceller;
class Transcriber;
class TurnRecognizer;

class Recorder : public QObject {
    Q_OBJECT

public:
    Recorder(Session session, const QString &directory, std::function<QString()> key,
             std::function<bool()> local, QObject *parent = nullptr);
    ~Recorder() override;

    void start();
    void stop();  // finishes the last turns, then emits finished()

    const Session &session() const { return m_session; }
    void setNames(const QString &title, const QString &app, bool edited);
    bool stopping() const { return m_stopping; }
    bool paused() const { return m_paused; }
    void setPaused(bool paused);
    double elapsed() const;
    float level(const QString &speaker) const;

signals:
    void changed();
    void problem(const QString &kind, const QString &message);
    void finished(const Session &session);

private:
    struct Side {
        QString speaker;
        std::unique_ptr<TurnRecognizer> recognizer;
        QVector<float> chunk;       // gathered to 100 ms before it's measured
        double offset = -1;         // when this side's first sample was heard
        qint64 frames = 0;
        float level = 0;
        int zeroChunks = 0;          // 100 ms chunks of exact silence in a row
        QProcess *encoder = nullptr;
    };

    void feed(Side &side, const QVector<float> &samples);
    void upsert(const Turn &turn);
    void remove(const QString &id);
    void save();
    void finish();
    QProcess *encoder(const QString &speaker);

    Session m_session;
    QString m_directory;
    std::function<QString()> m_key;
    Transcriber *m_transcriber;
    std::unique_ptr<EchoCanceller> m_echo;
    AudioSource *m_mic, *m_speakers;
    Side m_me, m_them;
    QElapsedTimer m_clock;
    QTimer m_saveSoon, m_patience;
    bool m_stopping = false;
    bool m_micWasDead = false;
    bool m_paused = false;
};
