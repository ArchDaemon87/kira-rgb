#include "daemon_ipc.h"

#include "backend.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <unistd.h>

QString defaultDaemonSocketPath() {
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty())
        return runtime + QStringLiteral("/kira-rgb.sock");
    return QStringLiteral("/tmp/kira-rgb-%1.sock").arg(static_cast<qulonglong>(::getuid()));
}

QString defaultStatusFilePath() {
    const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
    const QString base = stateHome.isEmpty() ? (QDir::homePath() + QStringLiteral("/.local/state")) : stateHome;
    return base + QStringLiteral("/kira-rgb/status.json");
}

bool daemonSendRequest(const QString &socketPath,
                       const QJsonObject &request,
                       QJsonObject *response,
                       QString *errorOut,
                       int timeoutMs) {
    QLocalSocket sock;
    sock.connectToServer(socketPath);
    if (!sock.waitForConnected(250)) {
        if (errorOut)
            *errorOut = sock.errorString();
        return false;
    }

    QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact);
    payload.append('\n');
    if (sock.write(payload) != payload.size() || !sock.waitForBytesWritten(timeoutMs)) {
        if (errorOut)
            *errorOut = sock.errorString();
        return false;
    }

    QByteArray buf;
    while (true) {
        while (!buf.contains('\n')) {
            if (!sock.waitForReadyRead(timeoutMs)) {
                if (errorOut)
                    *errorOut = sock.errorString();
                return false;
            }
            buf.append(sock.readAll());
        }
        const int nl = buf.indexOf('\n');
        const QByteArray line = buf.left(nl).trimmed();
        buf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            if (errorOut)
                *errorOut = QStringLiteral("Invalid daemon JSON response: %1").arg(err.errorString());
            return false;
        }
        const QJsonObject obj = doc.object();
        // Skip asynchronous broadcast events (e.g. animation preview ticks) while awaiting the RPC reply.
        if (obj.contains(QStringLiteral("event")) && !obj.contains(QStringLiteral("ok")))
            continue;
        if (response)
            *response = obj;
        return true;
    }
}

DaemonServer::DaemonServer(Backend *backend, const QString &socketPath, QObject *parent)
    : QObject(parent)
    , m_backend(backend)
    , m_socketPath(socketPath.isEmpty() ? defaultDaemonSocketPath() : socketPath) {}

DaemonServer::~DaemonServer() {
    stop();
}

bool DaemonServer::start(QString *errorOut) {
    // Only remove a stale socket if no live daemon answers on it.
    QJsonObject probeResp;
    if (QFile::exists(m_socketPath)) {
        if (daemonSendRequest(m_socketPath, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, &probeResp, nullptr, 300)) {
            if (errorOut)
                *errorOut = QStringLiteral("Another Kira-RGB daemon is already running at %1").arg(m_socketPath);
            return false;
        }
        QLocalServer::removeServer(m_socketPath);
    }

    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(m_socketPath)) {
        if (errorOut)
            *errorOut = m_server.errorString();
        return false;
    }

    connect(&m_server, &QLocalServer::newConnection, this, &DaemonServer::onNewConnection);
    connect(m_backend, &Backend::devicesChanged, this, &DaemonServer::broadcastState);
    connect(m_backend, &Backend::lightingChanged, this, &DaemonServer::broadcastState);
    connect(m_backend, &Backend::profilesChanged, this, &DaemonServer::broadcastState);
    connect(m_backend, &Backend::diagnosticsChanged, this, &DaemonServer::broadcastState);
    connect(m_backend, &Backend::themePaletteChanged, this, &DaemonServer::broadcastState);
    connect(m_backend, &Backend::previewColorsChanged, this, &DaemonServer::broadcastPreview);
    return true;
}

void DaemonServer::stop() {
    for (auto *c : m_clients) {
        c->disconnect(this);
        c->close();
        c->deleteLater();
    }
    m_clients.clear();
    m_buffers.clear();
    if (m_server.isListening())
        m_server.close();
}

void DaemonServer::onNewConnection() {
    while (m_server.hasPendingConnections()) {
        QLocalSocket *client = m_server.nextPendingConnection();
        if (!client)
            continue;
        m_clients.append(client);
        connect(client, &QLocalSocket::readyRead, this, [this, client] {
            m_buffers[client].append(client->readAll());
            auto &buf = m_buffers[client];
            while (true) {
                const int nl = buf.indexOf('\n');
                if (nl < 0)
                    break;
                const QByteArray line = buf.left(nl).trimmed();
                buf.remove(0, nl + 1);
                if (!line.isEmpty())
                    handleClientLine(client, line);
            }
        });
        connect(client, &QLocalSocket::disconnected, this, [this, client] {
            m_clients.removeAll(client);
            m_buffers.remove(client);
            client->deleteLater();
        });
    }
}

void DaemonServer::handleClientLine(QLocalSocket *client, const QByteArray &line) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
    QJsonObject resp;
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        resp.insert(QStringLiteral("ok"), false);
        resp.insert(QStringLiteral("error"), QStringLiteral("Invalid JSON request"));
    } else {
        m_activeRequestClient = client;
        resp = dispatchCommand(doc.object());
        m_activeRequestClient = nullptr;
    }
    QByteArray out = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    out.append('\n');
    client->write(out);
    client->flush();
}

QJsonObject DaemonServer::dispatchCommand(const QJsonObject &req) {
    const QString cmd = req.value(QStringLiteral("cmd")).toString();
    QJsonObject resp;
    resp.insert(QStringLiteral("ok"), true);

    if (cmd == QStringLiteral("ping")) {
        resp.insert(QStringLiteral("pong"), true);
        return resp;
    }

    if (cmd == QStringLiteral("state") || cmd == QStringLiteral("status")) {
        resp.insert(QStringLiteral("state"), m_backend->stateJson());
        return resp;
    }

    if (cmd == QStringLiteral("scan")) {
        m_backend->scanHardwareSync(true);
        resp.insert(QStringLiteral("state"), m_backend->stateJson());
        resp.insert(QStringLiteral("ok"), !m_backend->hasWriteErrors());
        return resp;
    }

    if (cmd == QStringLiteral("toggle")) {
        m_backend->toggleLights();
    } else if (cmd == QStringLiteral("off")) {
        m_backend->lightsOff();
    } else if (cmd == QStringLiteral("theme")) {
        m_backend->enableThemeSync();
    } else if (cmd == QStringLiteral("symphony")) {
        m_backend->enableThemeSymphony();
    } else if (cmd == QStringLiteral("restore")) {
        // Re-apply current state to hardware.
    } else if (cmd == QStringLiteral("setEffect")) {
        if (req.value(QStringLiteral("effect")).isString())
            m_backend->setEffectByName(req.value(QStringLiteral("effect")).toString());
        else
            m_backend->setEffect(req.value(QStringLiteral("effect")).toInt());
    } else if (cmd == QStringLiteral("setUseThemeColors")) {
        m_backend->setUseThemeColors(req.value(QStringLiteral("value")).toBool(true));
    } else if (cmd == QStringLiteral("setPrimaryColor")) {
        m_backend->setPrimaryColor(req.value(QStringLiteral("hex")).toString());
    } else if (cmd == QStringLiteral("setSecondaryColor")) {
        m_backend->setSecondaryColor(req.value(QStringLiteral("hex")).toString());
    } else if (cmd == QStringLiteral("addColor")) {
        m_backend->addColor(req.value(QStringLiteral("value")).toString());
    } else if (cmd == QStringLiteral("removeColor")) {
        m_backend->removeColor(req.value(QStringLiteral("index")).toInt(-1));
    } else if (cmd == QStringLiteral("setColorAt")) {
        m_backend->setColorAt(req.value(QStringLiteral("index")).toInt(0),
                              req.value(QStringLiteral("value")).toString());
    } else if (cmd == QStringLiteral("setBrightness")) {
        m_backend->setBrightness(req.value(QStringLiteral("value")).toInt(100));
    } else if (cmd == QStringLiteral("setSpeed")) {
        m_backend->setSpeed(req.value(QStringLiteral("value")).toInt(50));
    } else if (cmd == QStringLiteral("setDeviceEnabled")) {
        m_backend->setDeviceEnabled(req.value(QStringLiteral("id")).toString(),
                                    req.value(QStringLiteral("enabled")).toBool(true));
    } else if (cmd == QStringLiteral("setDeviceSync")) {
        m_backend->setDeviceSync(req.value(QStringLiteral("id")).toString(),
                                 req.value(QStringLiteral("sync")).toBool(true));
    } else if (cmd == QStringLiteral("setDeviceEffect")) {
        const QString id = req.value(QStringLiteral("id")).toString();
        if (req.value(QStringLiteral("effect")).isString())
            m_backend->setDeviceEffectByName(id, req.value(QStringLiteral("effect")).toString());
        else
            m_backend->setDeviceEffect(id, req.value(QStringLiteral("effect")).toInt());
    } else if (cmd == QStringLiteral("setDeviceColorSource")) {
        m_backend->setDeviceColorSource(req.value(QStringLiteral("id")).toString(),
                                        req.value(QStringLiteral("source")).toString());
    } else if (cmd == QStringLiteral("setDeviceThemeRole")) {
        m_backend->setDeviceThemeRole(req.value(QStringLiteral("id")).toString(),
                                      req.value(QStringLiteral("role")).toString());
    } else if (cmd == QStringLiteral("setDeviceCustomColor")) {
        m_backend->setDeviceCustomColor(req.value(QStringLiteral("id")).toString(),
                                        req.value(QStringLiteral("hex")).toString());
    } else if (cmd == QStringLiteral("setDeviceCustomSecondaryColor")) {
        m_backend->setDeviceCustomSecondaryColor(req.value(QStringLiteral("id")).toString(),
                                                 req.value(QStringLiteral("hex")).toString());
    } else if (cmd == QStringLiteral("addDeviceColor")) {
        m_backend->addDeviceColor(req.value(QStringLiteral("id")).toString(),
                                  req.value(QStringLiteral("value")).toString());
    } else if (cmd == QStringLiteral("removeDeviceColor")) {
        m_backend->removeDeviceColor(req.value(QStringLiteral("id")).toString(),
                                     req.value(QStringLiteral("index")).toInt(-1));
    } else if (cmd == QStringLiteral("setDeviceColorAt")) {
        m_backend->setDeviceColorAt(req.value(QStringLiteral("id")).toString(),
                                    req.value(QStringLiteral("index")).toInt(0),
                                    req.value(QStringLiteral("value")).toString());
    } else if (cmd == QStringLiteral("setDeviceSpeed")) {
        m_backend->setDeviceSpeed(req.value(QStringLiteral("id")).toString(),
                                  req.value(QStringLiteral("speed")).toInt(50));
    } else if (cmd == QStringLiteral("applyDeviceToCategory")) {
        m_backend->applyDeviceSettingsToCategory(req.value(QStringLiteral("id")).toString());
    } else if (cmd == QStringLiteral("resetAllDevicesToSync")) {
        m_backend->resetAllDevicesToSync();
    } else if (cmd == QStringLiteral("resizeDeviceZone")) {
        m_backend->resizeDeviceZone(req.value(QStringLiteral("id")).toString(),
                                    req.value(QStringLiteral("zone")).toInt(0),
                                    req.value(QStringLiteral("count")).toInt(0));
    } else if (cmd == QStringLiteral("saveProfile")) {
        resp.insert(QStringLiteral("ok"), m_backend->saveProfile(req.value(QStringLiteral("name")).toString()));
    } else if (cmd == QStringLiteral("applyProfile")) {
        resp.insert(QStringLiteral("ok"), m_backend->applyProfile(req.value(QStringLiteral("name")).toString()));
    } else if (cmd == QStringLiteral("deleteProfile")) {
        resp.insert(QStringLiteral("ok"), m_backend->deleteProfile(req.value(QStringLiteral("name")).toString()));
    } else {
        resp.insert(QStringLiteral("ok"), false);
        resp.insert(QStringLiteral("error"), QStringLiteral("Unknown daemon command: %1").arg(cmd));
        return resp;
    }

    if (req.value(QStringLiteral("syncFlush")).toBool(false)) {
        const bool writeOk = m_backend->flushHardwareSync();
        m_backend->saveConfigNow();
        if (!writeOk)
            resp.insert(QStringLiteral("ok"), false);
    }

    resp.insert(QStringLiteral("state"), m_backend->stateJson());
    return resp;
}

void DaemonServer::broadcastState() {
    if (m_clients.isEmpty())
        return;
    QJsonObject msg;
    msg.insert(QStringLiteral("event"), QStringLiteral("state"));
    msg.insert(QStringLiteral("state"), m_backend->stateJson());
    QByteArray out = QJsonDocument(msg).toJson(QJsonDocument::Compact);
    out.append('\n');
    for (auto *c : m_clients) {
        if (c != m_activeRequestClient && c->state() == QLocalSocket::ConnectedState)
            c->write(out);
    }
}

void DaemonServer::broadcastPreview() {
    if (m_clients.isEmpty())
        return;
    QJsonObject msg;
    msg.insert(QStringLiteral("event"), QStringLiteral("preview"));
    msg.insert(QStringLiteral("previewColors"), QJsonObject::fromVariantMap(m_backend->previewColors()));
    msg.insert(QStringLiteral("deviceErrors"), QJsonObject::fromVariantMap(m_backend->deviceErrors()));
    QByteArray out = QJsonDocument(msg).toJson(QJsonDocument::Compact);
    out.append('\n');
    for (auto *c : m_clients) {
        if (c != m_activeRequestClient && c->state() == QLocalSocket::ConnectedState)
            c->write(out);
    }
}
