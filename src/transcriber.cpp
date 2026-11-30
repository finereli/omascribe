#include "transcriber.h"

#include <QDateTime>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QDir>
#include <QTimer>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <limits>

static const char *MODEL = "gpt-transcribe";
static const int MAX_UPLOADS = 6;
static const qint64 OFFLINE_PATIENCE = 180'000;
static const qint64 LOCAL_PATIENCE = 180'000;   // busy or warming up
static const qint64 LOCAL_ANSWER = 60'000;      // from sending to the text
static const int LOCAL_ATTEMPTS = 4;

// 16 kHz mono 16-bit: 32 KB a second, so a 30-second turn is about 1 MB.
QByteArray encodeWav(const QVector<float> &samples) {
    const quint32 bytes = quint32(samples.size()) * 2;
    QByteArray out(44 + int(bytes), Qt::Uninitialized);
    char *p = out.data();
    auto u32 = [&](int at, quint32 v) { qToLittleEndian(v, p + at); };
    auto u16 = [&](int at, quint16 v) { qToLittleEndian(v, p + at); };
    memcpy(p, "RIFF", 4); u32(4, 36 + bytes); memcpy(p + 8, "WAVEfmt ", 8);
    u32(16, 16); u16(20, 1); u16(22, 1); u32(24, SAMPLE_RATE); u32(28, SAMPLE_RATE * 2);
    u16(32, 2); u16(34, 16); memcpy(p + 36, "data", 4); u32(40, bytes);
    for (int i = 0; i < samples.size(); i++) {
        const float s = std::clamp(samples[i], -1.0f, 1.0f);
        qToLittleEndian(qint16(s * 32767), p + 44 + i * 2);
    }
    return out;
}

Transcriber::Transcriber(std::function<QString()> key, QObject *parent)
    : QObject(parent), m_key(std::move(key)) {}

QString Transcriber::begin(const QString &speaker, double start) {
    Job job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.speaker = speaker;
    job.start = start;
    m_open.insert(job.id, job);
    // Show that this speaker is talking until the text arrives, unless it's
    // already clear no text is coming.
    if (blocker().isEmpty()) emit turn(turnOf(job, QStringLiteral("…"), false));
    return job.id;
}

void Transcriber::append(const QString &id, const QVector<float> &samples) {
    auto it = m_open.find(id);
    if (it != m_open.end()) it->samples += samples;
}

void Transcriber::end(const QString &id) {
    auto it = m_open.find(id);
    if (it == m_open.end()) return;
    Job job = *it;
    m_open.erase(it);
    job.prompt = m_context;
    m_waiting.append(job);
    pump();
}

bool Transcriber::idle() const {
    return m_running == 0 && m_retrying == 0 && m_open.isEmpty() && m_waiting.isEmpty();
}

QString Transcriber::blocker(QString *message) const {
    if (local()) return superwhisper.isEmpty() ? QStringLiteral("noSuperwhisper") : QString();
    const QString key = m_key();
    if (key.isEmpty()) return "noKey";
    if (m_refused.key == key && QDateTime::currentMSecsSinceEpoch() < m_refused.until) {
        if (message) *message = m_refused.message;
        return m_refused.kind;
    }
    return {};
}

Turn Transcriber::turnOf(const Job &job, const QString &text, bool isFinal) const {
    return {job.id, job.speaker, job.start, job.start + double(job.samples.size()) / SAMPLE_RATE, text, isFinal};
}

void Transcriber::pump() {
    while (m_running < (local() ? 1 : MAX_UPLOADS) && !m_waiting.isEmpty()) {
        Job job = m_waiting.takeFirst();
        QString message;
        const QString kind = blocker(&message);
        if (!kind.isEmpty()) { fail(job, kind, message); continue; }
        if (local()) sendLocal(job);
        else send(job);
    }
    checkDrained();
}

void Transcriber::send(Job job) {
    const QString key = m_key();
    m_running++;
    job.attempt++;

    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto field = [&](const char *name, const QByteArray &value) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader, QString("form-data; name=\"%1\"").arg(name));
        part.setBody(value);
        multi->append(part);
    };
    field("model", MODEL);
    field("response_format", "text");
    if (!job.prompt.isEmpty()) field("prompt", job.prompt.toUtf8());
    QHttpPart file;
    file.setHeader(QNetworkRequest::ContentDispositionHeader, "form-data; name=\"file\"; filename=\"turn.wav\"");
    file.setHeader(QNetworkRequest::ContentTypeHeader, "audio/wav");
    file.setBody(encodeWav(job.samples));
    multi->append(file);

    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    req.setTransferTimeout(30'000);
    QNetworkReply *reply = m_net.post(req, multi);
    multi->setParent(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, job, key] {
        reply->deleteLater();
        m_running--;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // An HTTP error still has a status; no status means the request never
        // got an answer: offline, DNS, timeout.
        const bool networkError = status == 0;
        handle(job, key, status, reply->readAll(), networkError, reply->errorString());
        pump();
    });
}

void Transcriber::handle(Job job, const QString &key, int status, const QByteArray &body, bool networkError,
                         const QString &errorText) {
    if (networkError) {
        if (!job.offlineSince) job.offlineSince = QDateTime::currentMSecsSinceEpoch();
        emit problem("offline", errorText);
        if (QDateTime::currentMSecsSinceEpoch() - job.offlineSince < OFFLINE_PATIENCE) retry(job, 5000);
        else fail(job, {});
        return;
    }
    if (status >= 200 && status < 300) {
        const QString text = QString::fromUtf8(body).trimmed();
        if (!text.isEmpty()) m_context = (m_context + " " + text).right(200);
        m_refused = {};
        emit turn(turnOf(job, text, true));
        emit problem({}, {});
        return;
    }

    QString message = QString::fromUtf8(body.left(200));
    QString code;
    const auto err = QJsonDocument::fromJson(body).object().value("error").toObject();
    if (!err.isEmpty()) { message = err["message"].toString(); code = err["code"].toString(); }

    if (status == 401 || status == 403) {
        const QString m = status == 401
            ? tr("OpenAI didn't accept this key. It may have been mistyped, deleted or revoked.")
            : tr("This key isn't allowed to transcribe audio. %1").arg(message);
        m_refused = {key, "rejected", m, std::numeric_limits<qint64>::max()};
        fail(job, "rejected", m);
    } else if (status == 429 && code == "insufficient_quota") {
        // Out of credit comes as a 429, like a rate limit, told apart by its code.
        m_refused = {key, "noCredit", {}, QDateTime::currentMSecsSinceEpoch() + 60'000};
        fail(job, "noCredit");
    } else if (status == 429 || status >= 500) {
        if (job.attempt < 6) retry(job, std::min(30, 1 << job.attempt) * 1000);
        else fail(job, {});
    } else {
        qWarning("Omascribe: turn not transcribed: %d %s", status, qPrintable(message));
        fail(job, {});
    }
}

// --- Superwhisper ---

QString Transcriber::findSuperwhisper() {
    // A systemd service's PATH may lack the user's own bin.
    const QString found = QStandardPaths::findExecutable("superwhisper");
    return !found.isEmpty() ? found
                            : QStandardPaths::findExecutable("superwhisper", {QDir::homePath() + "/.local/bin", "/opt/superwhisper/bin"});
}

void Transcriber::run(const QStringList &args, std::function<void(bool, const QJsonObject &)> done) {
    auto *p = new QProcess(this);
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;   // anything else also finishes
        p->deleteLater();
        done(false, {});
    });
    connect(p, &QProcess::finished, this, [p, done] {
        p->deleteLater();
        done(true, QJsonDocument::fromJson(p->readAllStandardOutput()).object());
    });
    // A CLI that hangs would hold up every turn behind it.
    QTimer::singleShot(10'000, p, [p] { p->kill(); });
    p->start(superwhisper, args);
}

void Transcriber::sendLocal(Job job) {
    m_running++;
    job.attempt++;
    auto t = std::make_shared<LocalTurn>();
    t->job = job;
    t->since = QDateTime::currentMSecsSinceEpoch();
    // Only the user can read it, and it goes with the turn.
    t->file = std::make_unique<QTemporaryFile>(QDir::tempPath() + "/omascribe-XXXXXX.wav");
    if (!t->file->open() || t->file->write(encodeWav(job.samples)) < 0 || !t->file->flush()) {
        localFailed(t, t->file->errorString());
        return;
    }
    askLocal(t, 0);
}

void Transcriber::askLocal(std::shared_ptr<LocalTurn> t, int delayMs) {
    QTimer::singleShot(delayMs, this, [this, t] {
        t->sentAt = QDateTime::currentSecsSinceEpoch();
        run({"transcribe", t->file->fileName()}, [this, t](bool started, const QJsonObject &reply) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (!started) {
                t->job.attempt = LOCAL_ATTEMPTS;
                localFailed(t, tr("Superwhisper couldn't be started."));
            } else if (reply["ok"].toBool()) {
                t->session = reply["session_id"].toInt(-1);
                t->since = now;
                readLocal(t, 300);
            } else if (now - t->since > LOCAL_PATIENCE) {
                localFailed(t, reply["error"].toString());
            } else {
                if (now - t->since > 10'000) emit problem("superwhisperBusy", reply["error"].toString());
                askLocal(t, 700);
            }
        });
    });
}

void Transcriber::readLocal(std::shared_ptr<LocalTurn> t, int delayMs) {
    QTimer::singleShot(delayMs, this, [this, t] {
        run({"read"}, [this, t](bool, const QJsonObject &r) {
            const qint64 made = qint64(r["createdAt"].toDouble());
            const bool fresh = made >= t->sentAt - 2;
            if (fresh && r["session_id"].toInt(-2) == t->session) {
                const QString error = r["error"].toString();
                if (!error.isEmpty()) { localFailed(t, error); return; }
                emit turn(turnOf(t->job, r["text"].toString().trimmed(), true));
                emit problem({}, {});
                localDone(t);
            } else if (fresh && r["session_id"].toInt(-2) > t->session) {
                localFailed(t, tr("a dictation took its place"));
            } else if (QDateTime::currentMSecsSinceEpoch() - t->since > LOCAL_ANSWER) {
                localFailed(t, tr("no answer"));
            } else {
                readLocal(t, 300);
            }
        });
    });
}

void Transcriber::localFailed(std::shared_ptr<LocalTurn> t, const QString &why) {
    qWarning("Omascribe: Superwhisper: %s", qPrintable(why));
    if (t->job.attempt < LOCAL_ATTEMPTS) {
        // Its worker needs a moment to come back.
        retry(t->job, 3000);
    } else {
        fail(t->job, "superwhisper", why);
    }
    localDone(t);
}

void Transcriber::localDone(const std::shared_ptr<LocalTurn> &) {
    m_running--;
    // Not from inside pump(), which may be what got us here.
    QTimer::singleShot(0, this, &Transcriber::pump);
}

void Transcriber::retry(Job job, int delayMs) {
    m_retrying++;
    QTimer::singleShot(delayMs, this, [this, job] {
        m_retrying--;
        m_waiting.prepend(job);
        pump();
    });
}

void Transcriber::fail(const Job &job, const QString &kind, const QString &message) {
    emit failed(turnOf(job, {}, true));
    if (!kind.isEmpty()) emit problem(kind, message);
}

void Transcriber::checkDrained() {
    if (idle()) emit drained();
}
