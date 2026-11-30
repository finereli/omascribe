#pragma once

// A call and its turns, and how they're written down. The Markdown matches
// what the Scribe browser extension writes, so agents read both alike.

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

struct Turn {
    QString id;
    QString speaker;        // "me" or "them"
    double start = 0;       // seconds into the call
    double end = 0;
    QString text;
    bool isFinal = false;

    QJsonObject toJson() const;
    static Turn fromJson(const QJsonObject &o);
};

struct Session {
    QString id;
    QString title;
    QString app;
    QString them;
    QStringList people;
    qint64 createdAt = 0;   // ms since the epoch
    double duration = 0;    // seconds
    int missingTurns = 0;
    bool titleEdited = false;
    bool recording = false;
    QString fileName;       // set when the transcript is first written, then kept
    QList<Turn> turns;

    QJsonObject toJson() const;
    static Session fromJson(const QJsonObject &o);
};

namespace Transcript {

QString duration(double seconds);
QString label(const Session &s, const QString &speaker);
bool isSolo(const Session &s);
QList<Turn> sorted(const Session &s);

// Consecutive turns by one speaker, as one paragraph.
struct Group {
    QString speaker;
    double start = 0;
    QStringList texts;
    bool pending = false;
};
QList<Group> groups(const QList<Turn> &turns);

// True when a turn from the mic is the other side's words coming back
// through the laptop speakers: most of its words are in a turn of theirs
// that was going on at the time. Echo cancellation catches most of it, but
// not all, on speakers with heavy processing like the MacBook's.
bool isEcho(const Turn &mine, const Turn &theirs);

// A note stopped within seconds with nothing said: a slip, not worth a file.
// Anything from a call, or with words that couldn't be transcribed, is kept.
bool isSlip(const Session &s);

QString fileName(const Session &s);
QString markdown(const Session &s);

}
