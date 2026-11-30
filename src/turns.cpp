#include "turns.h"

#include <cmath>

#include "transcriber.h"

static const double PAUSE_TO_END = 1.0;
static const double SOFT_LIMIT = 15;
static const double HARD_LIMIT = 30;
static const double PREROLL = 0.4;

float decibels(const QVector<float> &samples) {
    if (samples.isEmpty()) return -100;
    double sum = 0;
    for (float s : samples) sum += double(s) * s;
    return float(20 * std::log10(std::max(std::sqrt(sum / samples.size()), 1e-7)));
}

TurnRecognizer::TurnRecognizer(QString speaker, Transcriber *transcriber)
    : m_speaker(std::move(speaker)), m_transcriber(transcriber) {}

void TurnRecognizer::feed(const QVector<float> &samples, double t, float db) {
    const double length = double(samples.size()) / SAMPLE_RATE;
    const double end = t + length;

    // Track the noise floor: drop to quiet instantly, rise slowly, so a noisy
    // room doesn't count as speech and a quiet one stays sensitive.
    m_floorDb = db < m_floorDb ? db : std::min(m_floorDb + float(length * 0.5), -30.0f);
    const bool voiced = db > std::max(m_floorDb + 10, -55.0f);

    if (m_turn.isEmpty()) {
        m_preroll.append({samples, t});
        while (!m_preroll.isEmpty() && end - m_preroll.first().at > PREROLL) m_preroll.removeFirst();
        if (!voiced) return;
        m_turnStart = m_preroll.isEmpty() ? t : m_preroll.first().at;
        m_turn = m_transcriber->begin(m_speaker, m_turnStart);
        for (const auto &p : m_preroll) m_transcriber->append(m_turn, p.samples);
        m_preroll.clear();
        m_lastVoice = end;
        return;
    }

    m_transcriber->append(m_turn, samples);
    if (voiced) m_lastVoice = end;
    const double silence = end - m_lastVoice;
    const double elapsed = end - m_turnStart;
    if (silence > PAUSE_TO_END || (elapsed > SOFT_LIMIT && silence > 0.3) || elapsed > HARD_LIMIT) finishTurn();
}

void TurnRecognizer::finishTurn() {
    if (m_turn.isEmpty()) return;
    m_transcriber->end(m_turn);
    m_turn.clear();
}
