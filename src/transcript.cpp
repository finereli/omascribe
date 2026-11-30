#include "transcript.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

QJsonObject Turn::toJson() const {
    return {{"id", id}, {"speaker", speaker}, {"start", start}, {"end", end}, {"text", text}, {"isFinal", isFinal}};
}

Turn Turn::fromJson(const QJsonObject &o) {
    Turn t;
    t.id = o["id"].toString();
    t.speaker = o["speaker"].toString();
    t.start = o["start"].toDouble();
    t.end = o["end"].toDouble();
    t.text = o["text"].toString();
    t.isFinal = o["isFinal"].toBool();
    return t;
}

QJsonObject Session::toJson() const {
    QJsonArray ts;
    for (const auto &t : turns) ts.append(t.toJson());
    return {{"id", id}, {"title", title}, {"app", app}, {"them", them},
            {"people", QJsonArray::fromStringList(people)}, {"createdAt", double(createdAt)},
            {"duration", duration}, {"missingTurns", missingTurns}, {"titleEdited", titleEdited},
            {"recording", recording}, {"fileName", fileName}, {"turns", ts}};
}

Session Session::fromJson(const QJsonObject &o) {
    Session s;
    s.id = o["id"].toString();
    s.title = o["title"].toString();
    s.app = o["app"].toString();
    s.them = o["them"].toString();
    for (const auto &p : o["people"].toArray()) s.people << p.toString();
    s.createdAt = qint64(o["createdAt"].toDouble());
    s.duration = o["duration"].toDouble();
    s.missingTurns = o["missingTurns"].toInt();
    s.titleEdited = o["titleEdited"].toBool();
    s.recording = o["recording"].toBool();
    s.fileName = o["fileName"].toString();
    for (const auto &t : o["turns"].toArray()) s.turns << Turn::fromJson(t.toObject());
    return s;
}

namespace Transcript {

QString duration(double seconds) {
    const int s = std::max(0, int(std::floor(seconds)));
    const int h = s / 3600, m = (s % 3600) / 60, r = s % 60;
    const auto pad = [](int n) { return QString::number(n).rightJustified(2, '0'); };
    return h ? QString("%1:%2:%3").arg(h).arg(pad(m), pad(r)) : QString("%1:%2").arg(m).arg(pad(r));
}

QString label(const Session &s, const QString &speaker) {
    if (speaker == "me") return "Me";
    return s.them.isEmpty() ? "Them" : s.them;
}

// True when only the microphone said anything, e.g. a note said out loud.
bool isSlip(const Session &s) {
    return s.app.isEmpty() && s.turns.isEmpty() && s.missingTurns == 0 && s.duration < 30;
}

bool isSolo(const Session &s) {
    return std::none_of(s.turns.begin(), s.turns.end(),
                        [](const Turn &t) { return t.speaker == "them" && t.isFinal && !t.text.isEmpty(); });
}

QList<Turn> sorted(const Session &s) {
    QList<Turn> out = s.turns;
    std::stable_sort(out.begin(), out.end(), [](const Turn &a, const Turn &b) { return a.start < b.start; });
    return out;
}

QList<Group> groups(const QList<Turn> &turns) {
    QList<Group> out;
    for (const auto &t : turns) {
        if (t.text.isEmpty()) continue;
        if (!out.isEmpty() && out.last().speaker == t.speaker) {
            out.last().texts << t.text;
            out.last().pending = out.last().pending || !t.isFinal;
        } else {
            out.append({t.speaker, t.start, {t.text}, !t.isFinal});
        }
    }
    return out;
}

static QStringList words(const QString &text) {
    static const QRegularExpression notWord(R"([^\p{L}\p{N}]+)");
    return text.toLower().split(notWord, Qt::SkipEmptyParts);
}

bool isEcho(const Turn &mine, const Turn &theirs) {
    if (mine.speaker != "me" || theirs.speaker != "them" || !mine.isFinal || !theirs.isFinal) return false;
    // The echo starts while they're talking, or within a moment of it.
    if (mine.start > theirs.end + 2 || mine.end < theirs.start) return false;
    const QStringList mw = words(mine.text);
    if (mw.size() < 3) return false;
    QStringList tw = words(theirs.text);
    int shared = 0;
    for (const auto &w : mw) {
        const int i = tw.indexOf(w);
        if (i >= 0) { shared++; tw.removeAt(i); }
    }
    return shared >= 0.6 * mw.size();
}

static QDateTime local(qint64 ms) {
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::systemTimeZone());
}

// Named after the call's date and title, in local time, so ls sorts by date.
QString fileName(const Session &s) {
    QString title = s.title.isEmpty() ? "Call" : s.title;
    title.replace(QRegularExpression(R"([\\/:*?"<>|\x00-\x1f])"), "-");
    title = title.simplified().left(80);
    return local(s.createdAt).toString("yyyy-MM-dd HHmm") + " " + title + ".md";
}

static QString yaml(const QString &v) {
    // A JSON string is a valid YAML string, quotes and escapes included.
    const QByteArray j = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(j.mid(1, j.size() - 2));
}

QString markdown(const Session &s) {
    QList<Turn> turns;
    for (const auto &t : sorted(s))
        if (t.isFinal && !t.text.isEmpty() && t.text != QStringLiteral("…")) turns << t;

    const QString title = s.title.isEmpty() ? "Call" : s.title;
    QStringList front{"---", "title: " + yaml(title),
                      "date: " + local(s.createdAt).toOffsetFromUtc(local(s.createdAt).offsetFromUtc())
                                     .toString(Qt::ISODate),
                      "duration: " + yaml(duration(s.duration))};
    if (!s.app.isEmpty()) front << "app: " + yaml(s.app);
    if (!s.them.isEmpty()) front << "with: " + yaml(s.them);
    QStringList people;
    for (const auto &p : s.people) if (!p.isEmpty()) people << yaml(p);
    if (!people.isEmpty()) front << "people: [" + people.join(", ") + "]";
    if (s.missingTurns) front << QString("missing_turns: %1").arg(s.missingTurns);
    front << "scribe_id: " + s.id << "---";

    QString body;
    if (turns.isEmpty()) {
        body = "_Nothing was transcribed._";
    } else if (isSolo(s)) {
        QStringList texts;
        for (const auto &t : turns) texts << t.text;
        body = texts.join(' ');
    } else {
        QStringList paragraphs;
        for (const auto &g : groups(turns))
            paragraphs << QString("**%1** [%2]: %3").arg(label(s, g.speaker), duration(g.start), g.texts.join(' '));
        body = paragraphs.join("\n\n");
    }
    return front.join('\n') + "\n\n# " + title + "\n\n" + body + "\n";
}

}
