#pragma once

// The service's socket, at $XDG_RUNTIME_DIR/omascribe.sock. One JSON object
// per line each way.
//
// A client sends {"id": 1, "cmd": "toggle", "args": {}} and gets back
// {"id": 1, "ok": true, "data": ...} or {"id": 1, "ok": false, "error": "..."}.
// Every connected client also gets {"event": "state", "data": {...}} when
// anything changes, so the bar panel never polls. While recording, the
// sound levels make that up to ten times a second.

#include <QJsonObject>
#include <QList>
#include <QLocalServer>
#include <QObject>
#include <QTimer>

class Backend;
class QLocalSocket;

class Control : public QObject {
    Q_OBJECT

public:
    explicit Control(Backend *backend, QObject *parent = nullptr);

    static QString socketPath();
    bool listen(QString *error);

private:
    void handleLine(QLocalSocket *client, const QByteArray &line);
    void send(QLocalSocket *client, const QJsonObject &message);
    void broadcast();

    Backend *m_backend;
    QLocalServer m_server;
    QList<QLocalSocket *> m_clients;
    QTimer m_soon;
};
