#include "control.h"

#include <QDir>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>

#include "backend.h"

Control::Control(Backend *backend, QObject *parent) : QObject(parent), m_backend(backend) {
    // Changes come in bursts (a turn lands, its placeholder goes), so they're
    // gathered for a moment and sent as one state.
    m_soon.setSingleShot(true);
    m_soon.setInterval(30);
    connect(&m_soon, &QTimer::timeout, this, &Control::broadcast);
    connect(backend, &Backend::changed, &m_soon, qOverload<>(&QTimer::start));
    connect(backend, &Backend::levelsChanged, &m_soon, qOverload<>(&QTimer::start));

    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *client = m_server.nextPendingConnection()) {
            m_clients.append(client);
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                while (client->canReadLine()) handleLine(client, client->readLine().trimmed());
            });
            connect(client, &QLocalSocket::disconnected, this, [this, client] {
                m_clients.removeAll(client);
                client->deleteLater();
            });
            send(client, {{"event", "state"}, {"data", m_backend->state()}});
        }
    });
}

QString Control::socketPath() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty()) dir = QDir::tempPath();
    return dir + "/omascribe.sock";
}

bool Control::listen(QString *error) {
    // Two services would record every call twice, so ask first: Qt takes
    // over a socket file even while another server answers on it.
    QLocalSocket probe;
    probe.connectToServer(socketPath());
    if (probe.waitForConnected(300)) {
        *error = tr("Omascribe is already running.");
        return false;
    }
    // What's left is a socket from a service that crashed.
    QLocalServer::removeServer(socketPath());
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (m_server.listen(socketPath())) return true;
    *error = m_server.errorString();
    return false;
}

void Control::handleLine(QLocalSocket *client, const QByteArray &line) {
    if (line.isEmpty()) return;
    const auto msg = QJsonDocument::fromJson(line).object();
    const QJsonValue id = msg["id"];
    QString error;
    const QJsonValue data = m_backend->handle(msg["cmd"].toString(), msg["args"].toObject(), &error);
    QJsonObject reply{{"id", id}, {"ok", error.isEmpty()}};
    if (error.isEmpty()) reply["data"] = data;
    else reply["error"] = error;
    send(client, reply);
}

void Control::send(QLocalSocket *client, const QJsonObject &message) {
    client->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + "\n");
    client->flush();
}

void Control::broadcast() {
    if (m_clients.isEmpty()) return;
    const QJsonObject message{{"event", "state"}, {"data", m_backend->state()}};
    for (auto *client : m_clients) send(client, message);
}
