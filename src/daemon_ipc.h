#pragma once

#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QVector>

class Backend;

// Runtime UNIX domain socket used by `kira-rgb daemon` for zero-contention IPC.
QString defaultDaemonSocketPath();

// State file watched by the Omarchy top bar applet (reactive FileView, zero polling).
QString defaultStatusFilePath();

// Synchronous helper used by headless CLI and quick probes to talk to a running daemon.
bool daemonSendRequest(const QString &socketPath,
                       const QJsonObject &request,
                       QJsonObject *response,
                       QString *errorOut = nullptr,
                       int timeoutMs = 4000);

// Lightweight JSON-over-QLocalServer hosted by `kira-rgb daemon`.
class DaemonServer : public QObject {
    Q_OBJECT

public:
    explicit DaemonServer(Backend *backend, const QString &socketPath = {}, QObject *parent = nullptr);
    ~DaemonServer() override;

    bool start(QString *errorOut = nullptr);
    void stop();
    QString socketPath() const { return m_socketPath; }

private:
    void onNewConnection();
    void handleClientLine(QLocalSocket *client, const QByteArray &line);
    QJsonObject dispatchCommand(const QJsonObject &req);
    void broadcastState();
    void broadcastPreview();

    Backend *m_backend = nullptr;
    QString m_socketPath;
    QLocalServer m_server;
    QVector<QLocalSocket *> m_clients;
    QHash<QLocalSocket *, QByteArray> m_buffers;
    QLocalSocket *m_activeRequestClient = nullptr;
};
