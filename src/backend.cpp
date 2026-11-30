#include "backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include "callinfo.h"
#include "recorder.h"
#include "transcriber.h"

// The panel shows only the end of the call, the last few turns and the
// last words of each; the file has all of it.
static const int TRANSCRIPT_TAIL = 6;
static const int TURN_TAIL = 280;

// The end of a long turn, cut at a word, so the panel stays a glance.
static QString tail(const QString &text) {
    if (text.size() <= TURN_TAIL) return text;
    QString t = text.right(TURN_TAIL);
    const int space = t.indexOf(' ');
    if (space > 0 && space < 40) t = t.mid(space + 1);
    return QStringLiteral("… ") + t;
}

Backend::Backend(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_settingsPath(!settingsPath.isEmpty()
                         ? settingsPath
                         : QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                               + "/omascribe/settings.json") {
    loadSettings();
    connect(&m_watcher, &CallWatcher::started, this, [this](const QString &app) {
        if (!m_recorder && m_autoRecord) startRecording(app);
        else if (!m_recorder)
            notify(tr("Call in %1").arg(CallInfo::current(app).app), tr("Click Omascribe in the bar to record it."));
        emit changed();
    });
    connect(&m_watcher, &CallWatcher::ended, this, [this](const QString &app) {
        if (m_recorder && m_followApp == app) stopRecording();
        emit changed();
    });

    m_levels.setInterval(100);
    connect(&m_levels, &QTimer::timeout, this, &Backend::levelsChanged);
    // Meet shows the meeting's name in the tab title a moment after joining,
    // and you may switch tabs, so the name is looked for again now and then.
    m_names.setInterval(5000);
    connect(&m_names, &QTimer::timeout, this, &Backend::refreshNames);
}

Backend::~Backend() = default;

void Backend::start() {
    const int recovered = m_library.recover();
    if (recovered) notify(tr("Omascribe"), tr("Saved %n call(s) that were cut off.", "", recovered));
    loadRecent();
    exportAudio();
    m_watcher.start();
}

// --- Settings ---

void Backend::loadSettings() {
    QFile f(m_settingsPath);
    if (!f.open(QIODevice::ReadOnly)) return;
    const auto o = QJsonDocument::fromJson(f.readAll()).object();
    m_key = o["key"].toString();
    m_engine = o["engine"].toString();
    m_autoRecord = o["autoRecord"].toBool(true);
}

// The key is the only secret, so the file is readable by you alone.
void Backend::saveSettings() {
    QDir().mkpath(QFileInfo(m_settingsPath).absolutePath());
    QSaveFile f(m_settingsPath);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(QJsonDocument(QJsonObject{{"key", m_key}, {"autoRecord", m_autoRecord}, {"engine", m_engine}}).toJson());
    f.commit();
    emit changed();
}

QString Backend::key() const { return !m_key.isEmpty() ? m_key : qEnvironmentVariable("OPENAI_API_KEY"); }

void Backend::setKey(const QString &key) {
    m_key = key.trimmed();
    saveSettings();
    if (m_problemKind == "noKey" || m_problemKind == "rejected") setProblem({}, {});
}

// Until you choose: your key if there is one, else Superwhisper if it's
// installed, so a new install works with nothing to set up.
QString Backend::engine() const {
    if (!m_engine.isEmpty()) return m_engine;
    return key().isEmpty() && !Transcriber::findSuperwhisper().isEmpty() ? QStringLiteral("superwhisper")
                                                                         : QStringLiteral("openai");
}

void Backend::setEngine(const QString &engine) {
    m_engine = engine;
    saveSettings();
    // What was wrong with the other one no longer matters.
    if (m_problemKind != "deadMic") setProblem({}, {});
    if (m_recorder && this->engine() == "openai" && key().isEmpty()) setProblem("noKey", {});
}

void Backend::setAutoRecord(bool on) {
    if (on == m_autoRecord) return;
    m_autoRecord = on;
    saveSettings();
}

// --- Recording ---

void Backend::toggle() {
    if (m_recorder) {
        if (!m_recorder->stopping()) stopRecording();
        return;
    }
    startRecording(m_watcher.app());
}

void Backend::startRecording(const QString &app) {
    if (m_recorder) return;
    Session s;
    s.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    s.createdAt = QDateTime::currentMSecsSinceEpoch();
    if (!app.isEmpty()) {
        const auto info = CallInfo::current(app);
        s.app = info.app;
        s.title = !info.title.isEmpty() ? info.title : tr("%1 call").arg(info.app);
    } else {
        s.title = tr("Note");
    }
    m_followApp = app;
    m_startedAt = s.createdAt;
    m_recorder = new Recorder(s, m_library.callDir(s.id), [this] { return key(); },
                              [this] { return engine() == "superwhisper"; }, this);
    connect(m_recorder, &Recorder::changed, this, [this] {
        m_shown = m_recorder->session();
        emit changed();
    });
    connect(m_recorder, &Recorder::problem, this, &Backend::setProblem);
    connect(m_recorder, &Recorder::finished, this, &Backend::finished);
    m_recorder->start();
    m_shown = m_recorder->session();
    m_lastFile.clear();
    if (engine() == "openai" && key().isEmpty()) setProblem("noKey", {});
    m_levels.start();
    if (!app.isEmpty()) m_names.start();
    emit changed();
    if (!app.isEmpty()) notify(tr("Recording %1").arg(s.title), tr("Omascribe stops when the call ends."));
}

void Backend::stopRecording() {
    if (!m_recorder || m_recorder->stopping()) return;
    m_names.stop();
    m_levels.stop();
    m_recorder->stop();
    emit changed();
}

void Backend::refreshNames() {
    if (!m_recorder || m_followApp.isEmpty() || m_recorder->session().titleEdited) return;
    const auto info = CallInfo::current(m_followApp);
    // Only a real name replaces the one there; the app's name is a fallback.
    if (!info.title.isEmpty()) m_recorder->setNames(info.title, info.app, false);
}

void Backend::rename(const QString &title) {
    const QString t = title.simplified();
    if (t.isEmpty() || t == m_shown.title) return;
    if (m_recorder) {
        m_recorder->setNames(t, {}, true);
        return;
    }
    if (m_shown.id.isEmpty()) return;
    m_shown.title = t;
    m_shown.titleEdited = true;
    m_lastFile = m_library.write(m_shown);
    loadRecent();
    emit changed();
}

void Backend::finished(const Session &s) {
    const bool slip = Transcript::isSlip(s);
    m_shown = slip ? Session() : s;
    if (slip) QDir(m_library.callDir(s.id)).removeRecursively();
    else m_lastFile = m_library.write(m_shown);
    m_recorder->deleteLater();
    m_recorder = nullptr;
    exportAudio();
    m_followApp.clear();
    loadRecent();
    emit changed();
    if (slip) notify(tr("Nothing was said"), tr("The empty note wasn't saved."));
    else if (m_lastFile.isEmpty()) notify(tr("Omascribe couldn't save the transcript"), m_library.outDir());
    else notify(tr("Saved %1").arg(s.title), QFileInfo(m_lastFile).fileName());
    if (m_quitting) qApp->quit();
}

void Backend::quit() {
    if (!m_recorder) { qApp->quit(); return; }
    m_quitting = true;
    stopRecording();
}

void Backend::setProblem(const QString &kind, const QString &message) {
    if (message == m_problem && kind == m_problemKind) return;
    m_problem = message;
    m_problemKind = kind;
    emit changed();
}

// --- What the panel shows ---

QJsonObject Backend::state() const {
    const QString st = !m_recorder ? "idle" : m_recorder->stopping() ? "finishing" : "recording";
    QJsonArray transcript;
    const auto groups = Transcript::groups(Transcript::sorted(m_shown));
    for (qsizetype i = std::max<qsizetype>(0, groups.size() - TRANSCRIPT_TAIL); i < groups.size(); i++) {
        const auto &g = groups[i];
        QStringList texts = g.texts;
        texts.removeAll(QStringLiteral("…"));
        transcript.append(QJsonObject{{"speaker", g.speaker}, {"label", Transcript::label(m_shown, g.speaker)},
                                      {"time", Transcript::duration(g.start)}, {"text", tail(texts.join(' '))},
                                      {"pending", g.pending}});
    }
    QJsonObject o{{"state", st},
                  {"callApp", m_watcher.active() ? CallInfo::fromWindows({}, m_watcher.app()).app : QString()},
                  {"paused", m_recorder && m_recorder->paused()},
                  {"title", m_shown.title},
                  {"app", m_shown.app},
                  {"startedAt", double(m_recorder ? m_startedAt : 0)},
                  {"duration", m_shown.duration},
                  {"problem", m_problem},
                  {"problemKind", m_problemKind},
                  {"hasKey", !key().isEmpty()},
                  {"engine", engine()},
                  {"hasSuperwhisper", !Transcriber::findSuperwhisper().isEmpty()},
                  {"autoRecord", m_autoRecord},
                  {"lastFile", m_lastFile},
                  {"outDir", m_library.outDir()},
                  {"transcript", transcript},
                  {"recent", m_recent}};
    if (m_recorder) {
        o["levelMe"] = m_recorder->level("me");
        o["levelThem"] = m_recorder->level("them");
    }
    return o;
}

void Backend::loadRecent() {
    QJsonArray list;
    const QDir dir(m_library.outDir());
    const auto files = dir.entryInfoList({"*.md"}, QDir::Files, QDir::Time);
    for (int i = 0; i < files.size() && i < 8; i++) {
        const auto &f = files[i];
        // "2026-11-24 1702 Title.md": the date, then the title.
        const QString base = f.completeBaseName();
        const auto when = QDateTime::fromString(base.left(15), "yyyy-MM-dd HHmm");
        list.append(QJsonObject{{"path", f.absoluteFilePath()},
                                {"title", when.isValid() ? base.mid(16) : base},
                                {"at", when.isValid() ? double(when.toMSecsSinceEpoch()) : 0.0}});
    }
    m_recent = list;
}

QString Backend::transcriptText() const {
    QStringList lines;
    for (const auto &g : Transcript::groups(Transcript::sorted(m_shown)))
        lines << QString("[%1] %2: %3").arg(Transcript::duration(g.start), Transcript::label(m_shown, g.speaker),
                                            g.texts.join(' '));
    return lines.join("\n\n");
}

QJsonValue Backend::handle(const QString &cmd, const QJsonObject &args, QString *error) {
    if (cmd == "status") return state();
    if (cmd == "toggle") { toggle(); return state(); }
    if (cmd == "start") { startRecording(m_watcher.app()); return state(); }
    if (cmd == "stop") { stopRecording(); return state(); }
    if (cmd == "pause" || cmd == "resume" || cmd == "togglePause") {
        if (!m_recorder || m_recorder->stopping()) { *error = tr("Nothing is recording."); return {}; }
        m_recorder->setPaused(cmd == "togglePause" ? !m_recorder->paused() : cmd == "pause");
        return state();
    }
    if (cmd == "rename") { rename(args["title"].toString()); return state(); }
    if (cmd == "autoRecord") { setAutoRecord(args["on"].toBool()); return state(); }
    if (cmd == "engine") {
        const QString name = args["name"].toString();
        if (name != "openai" && name != "superwhisper" && name != "auto") {
            *error = tr("The engine is openai, superwhisper or auto.");
            return {};
        }
        if (name == "superwhisper" && Transcriber::findSuperwhisper().isEmpty()) {
            *error = tr("Superwhisper isn't installed.");
            return {};
        }
        setEngine(name == "auto" ? QString() : name);
        return state();
    }
    if (cmd == "key") { setKey(args["key"].toString()); return state(); }
    if (cmd == "transcript") {
        if (!args.contains("path")) return transcriptText();
        // Only transcripts: the socket isn't a way to read any file.
        const QFileInfo info(args["path"].toString());
        QFile f(info.absoluteFilePath());
        if (info.canonicalPath() != QFileInfo(m_library.outDir()).canonicalFilePath() || info.suffix() != "md"
            || !f.open(QIODevice::ReadOnly)) {
            *error = tr("No transcript there.");
            return {};
        }
        return QString::fromUtf8(f.readAll());
    }
    if (cmd == "open") { open(args["path"].toString()); return true; }
    *error = tr("Unknown command: %1").arg(cmd);
    return {};
}

void Backend::notify(const QString &title, const QString &body) {
    QProcess::startDetached("notify-send", {"-a", "Omascribe", "-i", "omascribe", title, body});
}

// --- Opening files ---

// A transcript opens in the app set for Markdown (Omarchy's is omawrite),
// else Omarchy's editor; a folder in the file manager. xdg-open alone sends
// .md to whatever handles plain text, often a terminal editor it can't start.
void Backend::open(const QString &path) {
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    QStringList command;
    if (path.endsWith(".md")) {
        QProcess q;
        q.start("xdg-mime", {"query", "default", "text/markdown"});
        q.waitForFinished(1000);
        const QString app = QString::fromUtf8(q.readAllStandardOutput()).trimmed();
        if (!app.isEmpty()) command = {"gtk-launch", app, path};
        else if (!QStandardPaths::findExecutable("omarchy-launch-editor").isEmpty())
            command = {"omarchy-launch-editor", path};
    }
    if (command.isEmpty()) command = {"xdg-open", path};
    // uwsm-app starts it as its own app in the session, so it outlives us
    // and the compositor treats it like anything opened from the launcher.
    if (!QStandardPaths::findExecutable("uwsm-app").isEmpty()) command = QStringList{"uwsm-app", "--"} + command;
    QProcess::startDetached(command.takeFirst(), command);
}

// --- Audio beside the transcript ---

// When a call is written, both sides go into one stereo Opus file next to
// the transcript, you on the left and them on the right, about 14 MB an
// hour. If transcription failed, the call is still there to listen to or
// transcribe again. The working copies go once the file is made. Calls
// that never got their file (Omascribe stopped mid-way) get it on the next
// start.
void Backend::exportAudio() {
    if (m_exporting) return;
    const QDir calls(m_library.callDir(QString()));
    for (const auto &id : calls.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (m_recorder && m_recorder->session().id == id) continue;
        const QString dir = calls.filePath(id);
        QFile f(dir + "/session.json");
        if (!f.open(QIODevice::ReadOnly)) continue;
        const Session s = Session::fromJson(QJsonDocument::fromJson(f.readAll()).object());
        if (s.fileName.isEmpty() || s.recording) continue;
        const QStringList sides = {dir + "/me.ogg", dir + "/them.ogg"};
        const bool me = QFileInfo(sides[0]).size() > 0, them = QFileInfo(sides[1]).size() > 0;
        if (!me && !them) continue;

        const QString target = m_library.outDir() + "/" + s.fileName.chopped(3) + ".ogg";
        const QString partial = target + ".part";
        QStringList args{"-hide_banner", "-loglevel", "error", "-y"};
        if (me && them) {
            args << "-i" << sides[0] << "-i" << sides[1] << "-filter_complex"
                 << "[0:a]apad[a];[1:a]apad[b];[a][b]amerge=inputs=2[out]" << "-map" << "[out]";
            if (s.duration > 0) args << "-t" << QString::number(s.duration, 'f', 2);
        } else {
            args << "-i" << (me ? sides[0] : sides[1]);
        }
        args << "-c:a" << "libopus" << "-b:a" << "32k" << "-f" << "ogg" << partial;

        m_exporting = true;
        auto *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::ForwardedChannels);
        connect(p, &QProcess::finished, this, [this, p, partial, target, sides](int code, QProcess::ExitStatus status) {
            p->deleteLater();
            m_exporting = false;
            if (code == 0 && status == QProcess::NormalExit && QFileInfo(partial).size() > 0) {
                QFile::remove(target);
                if (QFile::rename(partial, target))
                    for (const auto &side : sides) QFile::remove(side);
                // One at a time, so a backlog doesn't start a dozen ffmpegs.
                QTimer::singleShot(0, this, &Backend::exportAudio);
            } else {
                QFile::remove(partial);
                qWarning("Omascribe: couldn't write the audio for %s", qPrintable(target));
            }
        });
        p->start("ffmpeg", args);
        return;
    }
}
