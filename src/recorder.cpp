#include "recorder.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>

#include "audiosource.h"
#include "echocanceller.h"
#include "transcriber.h"
#include "turns.h"

// How long to wait for the last turns to come back once the call ends. A
// turn still out after this is left out of the transcript and counted as
// missing.
static const int FINISH_PATIENCE = 15'000;
static const int CHUNK = SAMPLE_RATE / 10;

Recorder::Recorder(Session session, const QString &directory, std::function<QString()> key, QObject *parent)
    : QObject(parent), m_session(std::move(session)), m_directory(directory), m_key(std::move(key)),
      m_transcriber(new Transcriber(m_key, this)), m_echo(std::make_unique<EchoCanceller>()),
      m_mic(new AudioSource(AudioSource::Microphone, this)),
      m_speakers(new AudioSource(AudioSource::Speakers, this)) {
    m_me.speaker = "me";
    m_them.speaker = "them";
    m_me.recognizer = std::make_unique<TurnRecognizer>("me", m_transcriber);
    m_them.recognizer = std::make_unique<TurnRecognizer>("them", m_transcriber);

    connect(m_transcriber, &Transcriber::turn, this, &Recorder::upsert);
    connect(m_transcriber, &Transcriber::failed, this, [this](const Turn &t) {
        remove(t.id);
        m_session.missingTurns++;
        save();
    });
    connect(m_transcriber, &Transcriber::problem, this, &Recorder::problem);
    connect(m_transcriber, &Transcriber::drained, this, [this] { if (m_stopping) finish(); });

    // The far end goes into the echo canceller before the mic frames that
    // carry its echo, so it's processed as it arrives.
    connect(m_speakers, &AudioSource::frames, this, [this](const QVector<float> &s) {
        m_echo->farEnd(s);
        feed(m_them, s);
    });
    connect(m_mic, &AudioSource::frames, this, [this](const QVector<float> &s) {
        QVector<float> clean = s;
        m_echo->nearEnd(clean);
        feed(m_me, clean);
    });
    for (auto *source : {m_mic, m_speakers})
        connect(source, &AudioSource::failed, this, [this](const QString &m) { emit problem("audio", m); });

    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(500);
    connect(&m_saveSoon, &QTimer::timeout, this, &Recorder::save);
    m_patience.setSingleShot(true);
    m_patience.setInterval(FINISH_PATIENCE);
    connect(&m_patience, &QTimer::timeout, this, &Recorder::finish);
}

Recorder::~Recorder() {
    for (auto *side : {&m_me, &m_them})
        if (side->encoder) { side->encoder->closeWriteChannel(); side->encoder->waitForFinished(2000); }
}

void Recorder::start() {
    QDir().mkpath(m_directory);
    m_session.recording = true;
    m_clock.start();
    m_me.encoder = encoder("me");
    m_them.encoder = encoder("them");
    m_mic->start();
    m_speakers->start();
    save();
}

// Each side as Opus, about 11 MB an hour, written as it's heard so a crash
// keeps everything up to the last second.
QProcess *Recorder::encoder(const QString &speaker) {
    auto *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    p->start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y", "-f", "f32le", "-ar", "16000", "-ac", "1",
                        "-i", "-", "-c:a", "libopus", "-b:a", "24k", "-application", "voip",
                        m_directory + "/" + speaker + ".ogg"});
    return p;
}

double Recorder::elapsed() const { return m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0; }

float Recorder::level(const QString &speaker) const { return speaker == "me" ? m_me.level : m_them.level; }

// While paused, nothing is heard: the audio file gets silence in its
// place, so it stays as long as the call and lines up with the transcript's
// times, and nothing goes to OpenAI.
void Recorder::setPaused(bool paused) {
    if (paused == m_paused || m_stopping) return;
    m_paused = paused;
    if (paused)
        for (auto *side : {&m_me, &m_them}) { side->recognizer->finishTurn(); side->level = 0; }
    emit changed();
}

void Recorder::feed(Side &side, const QVector<float> &heard) {
    if (m_stopping) return;
    const QVector<float> samples = m_paused ? QVector<float>(heard.size(), 0.0f) : heard;
    if (side.encoder && side.encoder->state() == QProcess::Running)
        side.encoder->write(reinterpret_cast<const char *>(samples.constData()), samples.size() * sizeof(float));
    if (m_paused) {
        // The clock keeps going, so turns after the pause keep their real times.
        if (side.offset >= 0) side.frames += samples.size();
        return;
    }
    side.chunk += samples;
    while (side.chunk.size() >= CHUNK) {
        const QVector<float> chunk = side.chunk.mid(0, CHUNK);
        side.chunk.remove(0, CHUNK);
        if (side.offset < 0) side.offset = std::max(0.0, elapsed() - double(CHUNK) / SAMPLE_RATE);
        const double t = side.offset + double(side.frames) / SAMPLE_RATE;
        side.frames += CHUNK;
        const float db = decibels(chunk);
        side.recognizer->feed(chunk, t, db);
        side.level = std::clamp((db + 60) / 60, 0.0f, 1.0f);
        // A mic sending exact zeros is broken (a stalled driver, a hardware
        // switch), never just quiet: a real room is never that silent. Say
        // so instead of recording nothing.
        side.zeroChunks = db <= -139 ? side.zeroChunks + 1 : 0;
        if (&side == &m_me && side.zeroChunks == 100)
            emit problem("deadMic", tr("Your microphone is sending pure silence, so your side isn't being recorded."));
        else if (&side == &m_me && side.zeroChunks == 0 && m_micWasDead)
            emit problem({}, {});
        if (&side == &m_me) m_micWasDead = side.zeroChunks >= 100;
    }
}

void Recorder::upsert(const Turn &turn) {
    // A blip of noise comes back as no words at all.
    if (turn.isFinal && turn.text.isEmpty()) { remove(turn.id); emit changed(); return; }
    auto &turns = m_session.turns;
    // Their words coming back through the speakers aren't yours. Either
    // turn can come back from OpenAI first, so check both ways.
    if (std::any_of(turns.begin(), turns.end(), [&](const Turn &t) { return Transcript::isEcho(turn, t); })) {
        remove(turn.id);
        emit changed();
        return;
    }
    turns.removeIf([&](const Turn &t) { return Transcript::isEcho(t, turn); });
    auto it = std::find_if(turns.begin(), turns.end(), [&](const Turn &t) { return t.id == turn.id; });
    if (it != turns.end()) *it = turn;
    else turns.append(turn);
    emit changed();
    m_saveSoon.start();
}

void Recorder::remove(const QString &id) {
    m_session.turns.removeIf([&](const Turn &t) { return t.id == id; });
}

void Recorder::setNames(const QString &title, const QString &app, bool edited) {
    if (!title.isEmpty() && (edited || !m_session.titleEdited)) m_session.title = title;
    if (edited) m_session.titleEdited = true;
    if (!app.isEmpty()) m_session.app = app;
    emit changed();
    m_saveSoon.start();
}

void Recorder::save() {
    QSaveFile file(m_directory + "/session.json");
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(m_session.toJson()).toJson(QJsonDocument::Compact));
    file.commit();
}

void Recorder::stop() {
    if (m_stopping) return;
    m_stopping = true;
    m_session.duration = elapsed();
    m_mic->stop();
    m_speakers->stop();
    for (auto *side : {&m_me, &m_them}) {
        side->recognizer->finishTurn();
        side->level = 0;
        if (side->encoder) side->encoder->closeWriteChannel();
    }
    emit changed();
    if (m_transcriber->idle()) finish();
    else m_patience.start();
}

void Recorder::finish() {
    if (!m_session.recording) return;
    m_patience.stop();
    m_session.recording = false;
    // Turns still waiting on OpenAI count as missing, so the transcript says so.
    const auto before = m_session.turns.size();
    m_session.turns.removeIf([](const Turn &t) { return !t.isFinal; });
    m_session.missingTurns += int(before - m_session.turns.size());
    save();
    // Each side's file is complete only once its encoder exits, and the
    // audio beside the transcript is made from them right after this.
    for (auto *side : {&m_me, &m_them})
        if (side->encoder && side->encoder->state() != QProcess::NotRunning) side->encoder->waitForFinished(5000);
    emit finished(m_session);
}
