#include "echocanceller.h"

#include <modules/audio_processing/include/audio_processing.h>

#include "audiosource.h"
#include "transcriber.h"

EchoCanceller::EchoCanceller() {
    m_apm = webrtc::AudioProcessingBuilder().Create();
    webrtc::AudioProcessing::Config config;
    config.echo_canceller.enabled = true;
    config.echo_canceller.mobile_mode = false;
    config.high_pass_filter.enabled = true;
    config.noise_suppression.enabled = true;
    config.noise_suppression.level = webrtc::AudioProcessing::Config::NoiseSuppression::kModerate;
    m_apm->ApplyConfig(config);
}

EchoCanceller::~EchoCanceller() { delete m_apm; }

void EchoCanceller::farEnd(const QVector<float> &samples) {
    const webrtc::StreamConfig stream(SAMPLE_RATE, 1);
    QVector<float> scratch(AudioSource::FRAME);
    for (int i = 0; i + AudioSource::FRAME <= samples.size(); i += AudioSource::FRAME) {
        const float *src = samples.constData() + i;
        float *dst = scratch.data();
        m_apm->ProcessReverseStream(&src, stream, stream, &dst);
    }
}

void EchoCanceller::nearEnd(QVector<float> &samples) {
    const webrtc::StreamConfig stream(SAMPLE_RATE, 1);
    for (int i = 0; i + AudioSource::FRAME <= samples.size(); i += AudioSource::FRAME) {
        float *frame = samples.data() + i;
        const float *src = frame;
        // The two pw-record streams run on their own clocks, so the true
        // delay isn't known; AEC3 finds it, and this is its starting guess.
        m_apm->set_stream_delay_ms(40);
        m_apm->ProcessStream(&src, stream, stream, &frame);
    }
}
