#pragma once

// Transcribes turns with OpenAI, one upload per turn, or with Superwhisper
// on this machine (below). The OpenAI side is a port of the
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
//
// Superwhisper takes one file at a time, through its CLI, and answers later:
// `transcribe FILE` gives a session id, and `read` shows the latest result.
// So turns go one by one, and these can happen:
// - Busy or warming up (you're dictating, the model is loading): wait.
// - Its worker died (it runs out of GPU memory on small machines) or a
//   dictation took our result's place: send the turn again.

#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTemporaryFile>
#include <QVector>
#include <functional>
#include <memory>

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

    // Whether to use Superwhisper, asked for every turn.
    std::function<bool()> local = [] { return false; };
    // Its command; empty when it isn't installed. Tests put a fake here.
    QString superwhisper = findSuperwhisper();
    static QString findSuperwhisper();

    // How long the last turns may take once the call is over. Superwhisper
    // works through them one by one, so it gets longer.
    int finishPatienceMs() const { return local() ? 90'000 : 15'000; }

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

    // A turn at Superwhisper: its file, and which answer is ours.
    struct LocalTurn {
        Job job;
        std::unique_ptr<QTemporaryFile> file;
        int session = -1;
        qint64 since = 0;      // ms, when it began waiting or was sent
        qint64 sentAt = 0;     // s, so an old answer with our id isn't taken
    };

    QString blocker(QString *message = nullptr) const;
    void pump();
    void send(Job job);
    void sendLocal(Job job);
    void askLocal(std::shared_ptr<LocalTurn> t, int delayMs);
    void readLocal(std::shared_ptr<LocalTurn> t, int delayMs);
    void localFailed(std::shared_ptr<LocalTurn> t, const QString &why);
    void localDone(const std::shared_ptr<LocalTurn> &t);
    void run(const QStringList &args, std::function<void(bool started, const QJsonObject &reply)> done);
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
