#pragma once

// Takes the other side of the call back out of the microphone, with WebRTC's
// echo canceller, the one Chrome uses. On laptop speakers the mic hears the
// call too, and without this every remote line would come back a second
// time as "Me". Omascribe has both signals in hand, so it cancels the echo
// itself rather than asking PipeWire to.

#include <QVector>
#include <memory>

namespace webrtc { class AudioProcessing; }

class EchoCanceller {
public:
    EchoCanceller();
    ~EchoCanceller();

    // What the speakers played, in 10 ms frames.
    void farEnd(const QVector<float> &samples);
    // What the mic heard, in 10 ms frames, cleaned in place.
    void nearEnd(QVector<float> &samples);

private:
    webrtc::AudioProcessing *m_apm = nullptr;
};
