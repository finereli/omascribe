#pragma once

// Cuts one speaker's audio into turns and hands them to the transcriber. A
// port of the extension's TurnRecognizer.
//
// A turn opens when this speaker starts talking and closes after a pause.
// Each turn is one upload, so turns stay short: the text shows up a second
// or two after the turn ends, and a long monologue still arrives in pieces.

#include <QList>
#include <QString>
#include <QVector>

class Transcriber;

float decibels(const QVector<float> &samples);

class TurnRecognizer {
public:
    TurnRecognizer(QString speaker, Transcriber *transcriber);

    // One chunk of 16 kHz audio that starts `t` seconds into the call.
    void feed(const QVector<float> &samples, double t, float db);
    void finishTurn();

private:
    struct Pre { QVector<float> samples; double at; };

    QString m_speaker;
    Transcriber *m_transcriber;
    QString m_turn;
    double m_turnStart = 0;
    double m_lastVoice = 0;
    QList<Pre> m_preroll;
    float m_floorDb = -60;
};
