#pragma once

// One side of the call as 16 kHz mono floats, read from pw-record. The mic
// is the default source; the other side is whatever the default speakers
// play, so it works for any app the call is in: a Meet tab, a side panel,
// WhatsApp, Zoom. Both follow the default devices, so plugging in
// headphones mid-call keeps recording.
//
// pw-record is restarted if it dies mid-call (PipeWire restarting, a device
// going away), so a hiccup leaves a gap instead of ending the recording.

#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QVector>

class AudioSource : public QObject {
    Q_OBJECT

public:
    enum Kind { Microphone, Speakers };
    explicit AudioSource(Kind kind, QObject *parent = nullptr);
    ~AudioSource() override;

    void start();
    void stop();

    // Whole 10 ms frames (160 samples each), as the echo canceller needs.
    static constexpr int FRAME = 160;

signals:
    void frames(const QVector<float> &samples);
    void failed(const QString &message);

private:
    void launch();
    void read();

    Kind m_kind;
    QProcess m_process;
    QByteArray m_pending;
    bool m_running = false;
    int m_restarts = 0;
};
