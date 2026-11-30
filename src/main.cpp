// omascribe - records and transcribes your calls, in any app.
//
// `omascribe serve` is the service (systemd runs it). Everything else is a
// command sent to it over its socket, for the terminal and for agents.

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTextStream>
#include <csignal>

#include "backend.h"
#include "control.h"

static const char *USAGE = R"(Usage: omascribe <command>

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

Transcripts are Markdown files in ~/Downloads/Scribe/.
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
