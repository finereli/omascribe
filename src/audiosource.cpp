#include "audiosource.h"

#include <QTimer>
#include <cstring>

AudioSource::AudioSource(Kind kind, QObject *parent) : QObject(parent), m_kind(kind) {
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &AudioSource::read);
    connect(&m_process, &QProcess::finished, this, [this](int code) {
        if (!m_running) return;
        const QString err = QString::fromUtf8(m_process.readAllStandardError()).trimmed();
        qWarning("Omascribe: pw-record (%s) exited with %d: %s", m_kind == Microphone ? "mic" : "speakers", code,
                 qPrintable(err));
        if (++m_restarts > 20) {
            emit failed(tr("Omascribe lost the %1 and couldn't get it back.")
                            .arg(m_kind == Microphone ? tr("microphone") : tr("call audio")));
            return;
        }
        QTimer::singleShot(1000, this, [this] { if (m_running) launch(); });
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_running = false;
            emit failed(tr("pw-record is missing. Install pipewire to record calls."));
        }
    });
}

AudioSource::~AudioSource() { stop(); }

void AudioSource::start() {
    m_running = true;
    m_restarts = 0;
    launch();
}

void AudioSource::launch() {
    m_pending.clear();
    QStringList args{"--raw", "--rate", "16000", "--channels", "1", "--format", "f32", "--latency", "20ms",
                     "-P", m_kind == Microphone ? "{ node.name = omascribe-mic, media.name = \"Omascribe microphone\" }"
                                                : "{ node.name = omascribe-speakers, media.name = \"Omascribe call audio\", "
                                                  "stream.capture.sink = true }",
                     "-"};
    m_process.start("pw-record", args);
}

void AudioSource::stop() {
    m_running = false;
    if (m_process.state() == QProcess::NotRunning) return;
    m_process.terminate();
    if (!m_process.waitForFinished(1000)) m_process.kill();
}

void AudioSource::read() {
    m_pending += m_process.readAllStandardOutput();
    const int bytesPerFrame = FRAME * int(sizeof(float));
    const int whole = int(m_pending.size()) / bytesPerFrame;
    if (!whole) return;
    QVector<float> out(whole * FRAME);
    std::memcpy(out.data(), m_pending.constData(), size_t(whole) * bytesPerFrame);
    m_pending.remove(0, whole * bytesPerFrame);
    emit frames(out);
}
