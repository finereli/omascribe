#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

#include "callinfo.h"
#include "callwatcher.h"
#include "echocanceller.h"
#include "library.h"
#include "transcriber.h"
#include "transcript.h"
#include "turns.h"

static QJsonObject stream(const QString &binary, bool passive = false) {
    QJsonObject props{{"application.process.binary", binary}};
    if (passive) props["node.passive"] = "true";
    return QJsonObject{{"properties", props}};
}

static Session sample() {
    Session s;
    s.id = "abc";
    s.title = "Weekly with Dana";
    s.app = "Google Meet";
    s.them = "Dana Levi";
    s.people = {"Dana Levi", "Omer"};
    s.createdAt = QDateTime(QDate(2026, 11, 12), QTime(16, 30, 0)).toMSecsSinceEpoch();
    s.duration = 2530;
    s.turns = {{"1", "me", 0, 2, "Hi.", true}, {"2", "them", 14, 16, "Hello.", true},
               {"3", "them", 17, 18, "How are you?", true}, {"4", "me", 20, 21, "…", false}};
    return s;
}

class OmascribeTests : public QObject {
    Q_OBJECT

private slots:
    void durationFormats() {
        QCOMPARE(Transcript::duration(0), QString("0:00"));
        QCOMPARE(Transcript::duration(2530), QString("42:10"));
        QCOMPARE(Transcript::duration(3657), QString("1:00:57"));
    }

    void markdownMatchesTheExtension() {
        const QString md = Transcript::markdown(sample());
        const QString head = "---\ntitle: \"Weekly with Dana\"\ndate: 2026-11-12T16:30:00";
        QCOMPARE(md.left(head.size()), head);
        QVERIFY(md.contains("duration: \"42:10\"\napp: \"Google Meet\"\nwith: \"Dana Levi\"\n"
                            "people: [\"Dana Levi\", \"Omer\"]\nscribe_id: abc\n---\n\n# Weekly with Dana\n\n"));
        // Consecutive turns join into one paragraph; pending turns are left out.
        QVERIFY(md.endsWith("**Me** [0:00]: Hi.\n\n**Dana Levi** [0:14]: Hello. How are you?\n"));
    }

    void soloNoteHasNoSpeakers() {
        Session s = sample();
        s.turns = {{"1", "me", 0, 2, "Remember the milk.", true}, {"2", "me", 3, 4, "And eggs.", true}};
        QVERIFY(Transcript::markdown(s).endsWith("\n\nRemember the milk. And eggs.\n"));
    }

    void fileNameIsDateAndTitle() {
        Session s = sample();
        s.title = "Q3: plans/ideas";
        QCOMPARE(Transcript::fileName(s), QString("2026-11-12 1630 Q3- plans-ideas.md"));
    }

    void aCallIsAnAppListeningAndPlaying() {
        const QJsonArray mic{stream("chromium"), stream("pw-record"), stream("", true)};
        QCOMPARE(CallWatcher::callingApps(mic, QJsonArray{stream("chromium")}), QStringList("chromium"));
        // Dictation uses the mic without playing anything.
        QCOMPARE(CallWatcher::callingApps(QJsonArray{stream("superwhisper")}, QJsonArray{stream("spotify")}),
                 QStringList());
        // Omascribe's own capture doesn't count.
        QCOMPARE(CallWatcher::callingApps(QJsonArray{stream("pw-record")}, QJsonArray{stream("pw-record")}),
                 QStringList());
    }

    // A level meter for the mic opens a silent output stream (a voice
    // assistant listening to you), and that isn't a call.
    void aSilentAppIsNotACall() {
        CallWatcher w;
        QSignalSpy started(&w, &CallWatcher::started), ended(&w, &CallWatcher::ended);
        for (int i = 0; i < 30; i++) w.observe("chromium", false);
        QCOMPARE(started.count(), 0);
        w.observe("chromium", true);
        QCOMPARE(started.count(), 1);
        // Once it's on, a quiet call is still a call.
        for (int i = 0; i < 30; i++) w.observe("chromium", false);
        QCOMPARE(ended.count(), 0);
    }

    void aSilentAppDoesNotHideACallInAnother() {
        const QJsonArray mics{stream("chromium"), stream("zoom")}, sinks{stream("zoom"), stream("chromium")};
        const QStringList apps = CallWatcher::callingApps(mics, sinks);
        QCOMPARE(apps, (QStringList{"chromium", "zoom"}));
        QCOMPARE(CallWatcher::pick(apps, "", {"zoom"}), QString("zoom"));
        QCOMPARE(CallWatcher::pick(apps, "zoom", {}), QString("zoom"));
        QCOMPARE(CallWatcher::pick(apps, "", {}), QString("chromium"));
        QCOMPARE(CallWatcher::pick({}, "zoom", {}), QString());
    }

    void soundIsCountedInSeconds() {
        auto bytes = [](const QVector<float> &v) {
            return QByteArray(reinterpret_cast<const char *>(v.constData()), v.size() * qsizetype(sizeof(float)));
        };
        QVector<float> tone(SAMPLE_RATE);
        for (int i = 0; i < tone.size(); i++) tone[i] = 0.1f * std::sin(i * 0.2f);
        QCOMPARE(CallWatcher::soundIn(bytes(QVector<float>(SAMPLE_RATE, 0.0f))), 0.0);
        QCOMPARE(CallWatcher::soundIn(bytes(QVector<float>(SAMPLE_RATE, 0.0002f))), 0.0);
        QCOMPARE(CallWatcher::soundIn(bytes(tone)), 1.0);
        QVERIFY(CallWatcher::soundIn(bytes(tone.mid(0, SAMPLE_RATE * 45 / 100))) < CallWatcher().enoughSound);
    }

    void onlyTheAppsOwnStreamsAreHeard() {
        auto playing = [](const char *binary, int serial) {
            return QJsonObject{{"properties", QJsonObject{{"application.process.binary", binary},
                                                          {"object.serial", QString::number(serial)}}}};
        };
        const QJsonArray sinks{playing("chromium", 7), playing("spotify", 8), playing("chromium", 9)};
        QCOMPARE(CallWatcher::streamsOf(sinks, "chromium"), (QSet<QString>{"7", "9"}));
        QCOMPARE(CallWatcher::streamsOf(sinks, ""), QSet<QString>());
    }

    void callsStartAndEndAfterAFewSeconds() {
        CallWatcher w;
        QSignalSpy started(&w, &CallWatcher::started), ended(&w, &CallWatcher::ended);
        w.observe("chromium");
        w.observe("");          // a blip
        w.observe("chromium");
        w.observe("chromium");
        QCOMPARE(started.count(), 0);
        w.observe("chromium");
        QCOMPARE(started.count(), 1);
        for (int i = 0; i < 3; i++) w.observe("");
        w.observe("chromium");  // back before it counted as over
        for (int i = 0; i < 3; i++) w.observe("");
        QCOMPARE(ended.count(), 0);
        w.observe("");
        QCOMPARE(ended.count(), 1);
        QCOMPARE(ended.first().first().toString(), QString("chromium"));
    }

    void meetTitlesNameTheCall() {
        const QJsonArray windows{
            QJsonObject{{"class", "kitty"}, {"title", "Meet - not this"}},
            QJsonObject{{"class", "chromium"}, {"title", "Meet - Dana Levi and Omer Katz - Chromium"}}};
        const auto info = CallInfo::fromWindows(windows, "chromium");
        QCOMPARE(info.title, QString("Dana Levi and Omer Katz"));
        QCOMPARE(info.app, QString("Google Meet"));

        const auto code = CallInfo::fromWindows(
            QJsonArray{QJsonObject{{"class", "chromium"}, {"title", "Meet - abc-defg-hij - Chromium"}}}, "chromium");
        QCOMPARE(code.title, QString());
        QCOMPARE(code.app, QString("Google Meet"));

        const auto none = CallInfo::fromWindows(
            QJsonArray{QJsonObject{{"class", "chromium"}, {"title", "‎‫Something else - Chromium‬‎"}}},
            "chromium");
        QCOMPARE(none.title, QString());
        QCOMPARE(none.app, QString("Chromium"));
    }

    void recoverFinishesCutOffCalls() {
        QTemporaryDir data, out;
        Session s = sample();
        s.recording = true;
        s.duration = 0;
        QDir().mkpath(data.path() + "/calls/abc");
        QFile f(data.path() + "/calls/abc/session.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(s.toJson()).toJson());
        f.close();

        Library lib(data.path(), out.path());
        QCOMPARE(lib.recover(), 1);
        const QString path = out.path() + "/2026-11-12 1630 Weekly with Dana.md";
        QVERIFY(QFile::exists(path));
        QFile md(path);
        QVERIFY(md.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(md.readAll());
        // The pending turn is counted as missing, and the duration is where
        // the last finished turn ended.
        QVERIFY(text.contains("missing_turns: 1"));
        QVERIFY(text.contains("duration: \"0:18\""));
        // Recovered once; a second start finds nothing to do.
        QCOMPARE(lib.recover(), 0);
    }

    void renamingKeepsTheFile() {
        QTemporaryDir data, out;
        Library lib(data.path(), out.path());
        Session s = sample();
        const QString first = lib.write(s);
        s.title = "Renamed";
        QCOMPARE(lib.write(s), first);
        QFile md(first);
        QVERIFY(md.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(md.readAll()).contains("# Renamed"));
        QCOMPARE(QDir(out.path()).entryList(QDir::Files).size(), 1);
    }

    void turnsOpenOnVoiceAndCloseOnSilence() {
        Transcriber t([] { return QString(); });  // no key: each turn fails at once
        QSignalSpy failed(&t, &Transcriber::failed);
        TurnRecognizer r("them", &t);
        const int n = SAMPLE_RATE / 10;
        QVector<float> quiet(n, 0.0f), loud(n);
        for (int i = 0; i < n; i++) loud[i] = 0.3f * std::sin(i * 0.2f);
        double at = 0;
        auto feed = [&](const QVector<float> &s, int times) {
            for (int i = 0; i < times; i++, at += 0.1) r.feed(s, at, decibels(s));
        };
        feed(quiet, 20);
        feed(loud, 10);
        feed(quiet, 12);
        QCOMPARE(failed.count(), 1);
        const Turn turn = failed.first().first().value<Turn>();
        QCOMPARE(turn.speaker, QString("them"));
        // It starts with the preroll, just before the voice.
        QVERIFY(turn.start > 1.5 && turn.start < 2.0);
    }

    // A fake Superwhisper: see tests/fake-superwhisper. Its first turn goes
    // wrong the way `trouble` says.
    void superwhisperTurns_data() {
        QTest::addColumn<QString>("trouble");
        QTest::newRow("works") << "none";
        QTest::newRow("busy first") << "busy";
        QTest::newRow("worker dies first") << "dies";
        QTest::newRow("a dictation takes its place") << "dictation";
    }
    void superwhisperTurns() {
        QFETCH(QString, trouble);
        QTemporaryDir dir;
        const QString fake = dir.filePath("superwhisper");
        QVERIFY(QFile::copy(QFINDTESTDATA("fake-superwhisper"), fake));
        QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QFile f(dir.filePath("trouble"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(trouble.toUtf8());
        f.close();

        Transcriber t([] { return QString(); });
        t.local = [] { return true; };
        t.superwhisper = fake;
        QSignalSpy turns(&t, &Transcriber::turn), failed(&t, &Transcriber::failed), drained(&t, &Transcriber::drained);
        QStringList ids;
        for (const char *who : {"me", "them"}) {
            const QString id = t.begin(who, 0);
            t.append(id, QVector<float>(SAMPLE_RATE, 0.1f));
            ids << id;
        }
        for (const auto &id : ids) t.end(id);
        QTRY_VERIFY_WITH_TIMEOUT(t.idle() && drained.count() > 0, 15000);
        QCOMPARE(failed.count(), 0);
        QStringList finals;
        for (const auto &call : turns) {
            const Turn turn = call.first().value<Turn>();
            if (turn.isFinal) { finals << turn.id; QVERIFY(turn.text.startsWith("turn ")); }
        }
        finals.sort();
        ids.sort();
        QCOMPARE(finals, ids);
    }

    void withoutSuperwhisperTurnsFailAtOnce() {
        Transcriber t([] { return QString(); });
        t.local = [] { return true; };
        t.superwhisper.clear();
        QSignalSpy failed(&t, &Transcriber::failed), problem(&t, &Transcriber::problem);
        t.end(t.begin("me", 0));
        QCOMPARE(failed.count(), 1);
        QCOMPARE(problem.first().first().toString(), QString("noSuperwhisper"));
    }

    void onlyEmptyShortNotesAreSlips() {
        Session note;
        note.duration = 7;
        QVERIFY(Transcript::isSlip(note));
        Session call = note;
        call.app = "Google Meet";
        QVERIFY(!Transcript::isSlip(call));
        Session spoken = note;
        spoken.turns << Turn{"a", "me", 1, 2, "Remember the milk.", true};
        QVERIFY(!Transcript::isSlip(spoken));
        Session failed = note;
        failed.missingTurns = 1;
        QVERIFY(!Transcript::isSlip(failed));
        Session longer = note;
        longer.duration = 60;
        QVERIFY(!Transcript::isSlip(longer));
    }

    void echoesOfTheirWordsAreDropped() {
        const Turn theirs{"t", "them", 3, 14, "Hi Omer, thanks for joining. I think two hundred dollars a month is right. "
                                               "Let us also bring the team to the next meeting.", true};
        const Turn echo{"m", "me", 9, 14, "I think two hundred collars a month is right. Let us also bring the tweet to the next.", true};
        const Turn reply{"r", "me", 15, 18, "Sounds good, I'll send the invite tonight.", true};
        const Turn agree{"a", "me", 15, 16, "Yes, right.", true};
        QVERIFY(Transcript::isEcho(echo, theirs));
        QVERIFY(!Transcript::isEcho(reply, theirs));
        QVERIFY(!Transcript::isEcho(agree, theirs));   // too short to call
        QVERIFY(!Transcript::isEcho(theirs, echo));    // only the mic echoes
    }

    void wavHeaderIsSixteenKilohertzMono() {
        const QByteArray wav = encodeWav(QVector<float>(16000, 0.5f));
        QCOMPARE(wav.size(), 44 + 32000);
        QCOMPARE(wav.left(4), QByteArray("RIFF"));
        QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 24), quint32(16000));
    }

    void echoCancellerRemovesTheFarEnd() {
        EchoCanceller aec;
        // The mic hears exactly what the speakers play, a little later. After
        // a few seconds to converge, very little of it should be left.
        const int frame = 160;
        QVector<float> history;
        double inBefore = 0, outAfter = 0, inAfter = 0;
        quint32 seed = 1;
        for (int f = 0; f < 600; f++) {
            QVector<float> far(frame);
            for (auto &v : far) { seed = seed * 1664525 + 1013904223; v = ((seed >> 9) / float(1 << 23) - 0.5f) * 0.4f; }
            history += far;
            aec.farEnd(far);
            QVector<float> mic(frame, 0.0f);
            const int delay = 480;  // 30 ms
            if (history.size() >= frame + delay)
                for (int i = 0; i < frame; i++) mic[i] = 0.5f * history[history.size() - frame - delay + i];
            double e = 0;
            for (float v : mic) e += v * v;
            aec.nearEnd(mic);
            double o = 0;
            for (float v : mic) o += v * v;
            if (f < 100) inBefore += e;
            if (f >= 400) { inAfter += e; outAfter += o; }
        }
        QVERIFY(inBefore > 0);
        // At least 15 dB quieter once converged.
        QVERIFY2(outAfter < inAfter / 30, qPrintable(QString("in %1 out %2").arg(inAfter).arg(outAfter)));
    }
};

Q_DECLARE_METATYPE(Turn)

QTEST_MAIN(OmascribeTests)
#include "omascribe_tests.moc"
