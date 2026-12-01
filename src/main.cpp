// omascribe - records and transcribes your calls, in any app.
//
// `omascribe serve` is the service (systemd runs it). Everything else is a
// command sent to it over its socket, for the terminal and for agents.

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTextStream>
#include <csignal>

#include "backend.h"
#include "control.h"

static const char *USAGE = R"(Usage: omascribe <command>

  setup              Put it in the bar, and start it now and at login
  serve              Run the service (systemd does this)
  status [--json]    What it's doing
  toggle             Record, or stop recording
  start | stop       Record a note, or stop
  pause | resume     Pause the recording without ending it
  rename <title>     Rename the current or last call
  auto on|off        Record calls by itself, or not
  key <openai-key>   Set the OpenAI key
  engine <name>      Transcribe with openai, superwhisper, or auto to pick
  transcript         Print the current or last call's transcript
  open <path>        Open a transcript in your Markdown app, or a folder

Transcripts are Markdown files in ~/Downloads/Omascribe/.
)";

static int serve(QCoreApplication &app) {
    Backend backend;
    Control control(&backend);
    QString error;
    if (!control.listen(&error)) {
        QTextStream(stderr) << error << "\n";
        return 1;
    }
    // systemd stops the service with SIGTERM (logout, shutdown, restart).
    // A recording in progress gets its last turns and its file first.
    static Backend *running = &backend;
    auto quit = [](int) { QMetaObject::invokeMethod(running, &Backend::quit, Qt::QueuedConnection); };
    std::signal(SIGTERM, quit);
    std::signal(SIGINT, quit);
    backend.start();
    return app.exec();
}

static bool run(const QString &program, const QStringList &args) {
    if (QProcess::execute(program, args) == 0) return true;
    QTextStream(stderr) << "This failed: " << program << " " << args.join(' ') << "\n";
    return false;
}

// A package can't do this: the service and the bar belong to each user.
static int setup() {
    QTextStream err(stderr);
    const QString plugin = QStringLiteral("/usr/share/omascribe/plugin");
    const QString plugins = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/omarchy/plugins";
    const QString link = plugins + "/omascribe";
    if (!run("systemctl", {"--user", "daemon-reload"}) || !run("systemctl", {"--user", "enable", "--now", "omascribe"})) return 1;
    if (QStandardPaths::findExecutable("omarchy").isEmpty()) {
        err << "Omascribe is running. The bar widget needs Omarchy; use the commands here without it.\n";
        return 0;
    }
    // A link of your own, to a clone you're working on, stays.
    const QFileInfo existing(link);
    if (!existing.exists()) {
        if (existing.isSymLink()) QFile::remove(link);
        if (!QDir().mkpath(plugins) || !QFile::link(plugin, link)) {
            err << "Couldn't link " << plugin << " into " << plugins << ".\n";
            return 1;
        }
    }
    if (!run("omarchy-shell", {"shell", "rescanPlugins"}) || !run("omarchy", {"bar", "put", "omascribe"})) return 1;
    QTextStream(stdout) << "Omascribe is in the bar.\n";
    return 0;
}

static int command(const QString &cmd, const QJsonObject &args, bool json) {
    QLocalSocket sock;
    sock.connectToServer(Control::socketPath());
    if (!sock.waitForConnected(1000)) {
        QTextStream(stderr) << "Omascribe isn't running. Start it with: systemctl --user start omascribe\n";
        return 1;
    }
    sock.write(QJsonDocument(QJsonObject{{"id", 1}, {"cmd", cmd}, {"args", args}}).toJson(QJsonDocument::Compact) + "\n");
    sock.flush();
    // The first line is the state it sends everyone; the reply comes after.
    while (sock.waitForReadyRead(5000) || sock.canReadLine()) {
        while (sock.canReadLine()) {
            const auto msg = QJsonDocument::fromJson(sock.readLine()).object();
            if (msg.contains("event")) continue;
            QTextStream out(stdout), err(stderr);
            if (!msg["ok"].toBool()) { err << msg["error"].toString() << "\n"; return 1; }
            const QJsonValue data = msg["data"];
            if (json) {
                out << (data.isObject() ? QJsonDocument(data.toObject()).toJson() : data.toString().toUtf8() + "\n");
            } else if (data.isString()) {
                out << data.toString() << "\n";
            } else {
                const auto s = data.toObject();
                const QString state = s["state"].toString();
                if (state == "recording") out << (s["paused"].toBool() ? "Paused: " : "Recording: ") << s["title"].toString() << "\n";
                else if (state == "finishing") out << "Finishing: " << s["title"].toString() << "\n";
                else if (!s["callApp"].toString().isEmpty()) out << "Call in " << s["callApp"].toString() << ", not recording\n";
                else out << (s["autoRecord"].toBool() ? "Listening for calls\n" : "Auto-record is off\n");
                if (!s["problem"].toString().isEmpty()) out << s["problem"].toString() << "\n";
                if (!s["lastFile"].toString().isEmpty() && state == "idle") out << "Last: " << s["lastFile"].toString() << "\n";
            }
            return 0;
        }
    }
    QTextStream(stderr) << "Omascribe didn't answer.\n";
    return 1;
}

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("omascribe");
    app.setApplicationVersion("0.1.0");

    QStringList a = app.arguments().mid(1);
    const bool json = a.removeAll("--json") > 0;
    const QString cmd = a.value(0);

    if (cmd == "serve") return serve(app);
    if (cmd == "setup") return setup();
    if (cmd == "status" || cmd == "toggle" || cmd == "start" || cmd == "stop" || cmd == "transcript" || cmd == "pause" || cmd == "resume")
        return command(cmd, {}, json);
    if (cmd == "rename" && a.size() > 1) return command("rename", {{"title", a.mid(1).join(' ')}}, json);
    if (cmd == "auto" && (a.value(1) == "on" || a.value(1) == "off"))
        return command("autoRecord", {{"on", a.value(1) == "on"}}, json);
    if (cmd == "open" && a.size() == 2) return command("open", {{"path", QFileInfo(a.value(1)).absoluteFilePath()}}, json);
    if (cmd == "engine" && a.size() == 2) return command("engine", {{"name", a.value(1)}}, json);
    if (cmd == "key" && a.size() == 2) return command("key", {{"key", a.value(1)}}, json);
    if (cmd == "--version") { QTextStream(stdout) << app.applicationVersion() << "\n"; return 0; }

    QTextStream(cmd.isEmpty() || cmd == "--help" || cmd == "help" ? stdout : stderr) << USAGE;
    return cmd.isEmpty() || cmd == "--help" || cmd == "help" ? 0 : 1;
}
