#pragma once

// Transcribes turns with OpenAI, one upload per turn. A port of the
// extension's RecognitionQueue, which was a port of the Mac app's.
//
// Turns upload a few at a time and land in any order; each carries its own
// start time, so the transcript sorts itself. No language is set: OpenAI
// works it out per turn, which matters for calls that switch between Hebrew
// and English.
//
// What can go wrong:
// - No key, or a key OpenAI rejects: fail at once, and keep failing fast
//   until the key changes.
// - Out of credit: fail, and don't try again for a minute.
// - Rate limits and server errors: retry with backoff.
// - Offline: keep retrying for a few minutes, so a dropped connection
//   catches up instead of losing turns.

#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVector>
#include <functional>

#include "transcript.h"

constexpr int SAMPLE_RATE = 16000;

QByteArray encodeWav(const QVector<float> &samples);

class Transcriber : public QObject {
    Q_OBJECT

public:
    explicit Transcriber(std::function<QString()> key, QObject *parent = nullptr);

    QString begin(const QString &speaker, double start);
    void append(const QString &id, const QVector<float> &samples);
    void end(const QString &id);

    bool idle() const;

    // The endpoint, so tests can point it at a fake server.
    QString url = "https://api.openai.com/v1/audio/transcriptions";

signals:
    void turn(const Turn &turn);          // every placeholder and result
    void failed(const Turn &turn);        // a turn that couldn't be transcribed
    void problem(const QString &kind, const QString &message);  // kind "" clears it
    void drained();

private:
    struct Job {
        QString id, speaker, prompt;
        double start = 0;
        QVector<float> samples;
        int attempt = 0;
        qint64 offlineSince = 0;
    };

    QString blocker(QString *message = nullptr) const;
    void pump();
    void send(Job job);
    void handle(Job job, const QString &key, int status, const QByteArray &body, bool networkError,
                const QString &errorText);
    void retry(Job job, int delayMs);
    void fail(const Job &job, const QString &kind, const QString &message = {});
    Turn turnOf(const Job &job, const QString &text, bool isFinal) const;
    void checkDrained();

    std::function<QString()> m_key;
    QNetworkAccessManager m_net;
    QHash<QString, Job> m_open;
    QList<Job> m_waiting;
    int m_running = 0;
    int m_retrying = 0;
    QString m_context;
    struct { QString key, kind, message; qint64 until = 0; } m_refused;
};
