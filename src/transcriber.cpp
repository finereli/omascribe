#include "transcriber.h"

#include <QDateTime>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QTimer>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <limits>

static const char *MODEL = "gpt-transcribe";
static const int MAX_UPLOADS = 6;
static const qint64 OFFLINE_PATIENCE = 180'000;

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
    while (m_running < MAX_UPLOADS && !m_waiting.isEmpty()) {
        Job job = m_waiting.takeFirst();
        QString message;
        const QString kind = blocker(&message);
        if (!kind.isEmpty()) { fail(job, kind, message); continue; }
        send(job);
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
        qWarning("Scribe: turn not transcribed: %d %s", status, qPrintable(message));
        fail(job, {});
    }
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
