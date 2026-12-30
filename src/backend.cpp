#include "backend.h"

#include "daemon_ipc.h"
#include "hardware_scanner.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QMutexLocker>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

constexpr int kAnimFrameMs = 45;
constexpr int kKeepAliveTickMs = 15000;
constexpr int kSaveDebounceMs = 250;

uint32_t stableSeed(const QString &s) {
    uint32_t h = 2166136261u;
    for (QChar c : s) {
        h ^= static_cast<uint32_t>(c.unicode());
        h *= 16777619u;
    }
    return h;
}

constexpr int kMaxColorStops = 8;

QVariantList buildActiveColorsList(ColorSource source,
                                   const QStringList &themeKeys,
                                   const QVector<RgbColor> &customColors,
                                   const ThemeRoles &themeRoles) {
    QVariantList out;
    if (source == ColorSource::Custom) {
        const QVector<RgbColor> cols = customColors.isEmpty()
                                           ? QVector<RgbColor>{{255, 0, 255}, {255, 255, 0}}
                                           : customColors;
        for (int i = 0; i < cols.size(); ++i) {
            const QString hex = cols[i].toHex();
            out.append(QVariantMap{
                {QStringLiteral("index"), i},
                {QStringLiteral("key"), hex},
                {QStringLiteral("hex"), hex},
            });
        }
        return out;
    }

    const QStringList keys = themeKeys.isEmpty()
                                 ? QStringList{QStringLiteral("accent"), QStringLiteral("secondary")}
                                 : themeKeys;
    for (int i = 0; i < keys.size(); ++i) {
        const RgbColor c = resolveThemeKey(themeRoles, keys[i]);
        out.append(QVariantMap{
            {QStringLiteral("index"), i},
            {QStringLiteral("key"), keys[i]},
            {QStringLiteral("hex"), c.toHex()},
        });
    }
    return out;
}

QString nextUnusedThemeKey(const QStringList &existing, const ThemeRoles &roles) {
    for (const QString &k : roles.orderedKeys) {
        if (!existing.contains(k, Qt::CaseInsensitive))
            return k;
    }
    static const QStringList fallbacks = {
        QStringLiteral("tertiary"), QStringLiteral("blue"),   QStringLiteral("red"),
        QStringLiteral("yellow"),   QStringLiteral("green"),  QStringLiteral("orange"),
        QStringLiteral("magenta"),  QStringLiteral("cyan"),   QStringLiteral("accent"),
    };
    for (const QString &k : fallbacks) {
        if (!existing.contains(k, Qt::CaseInsensitive))
            return k;
    }
    return QStringLiteral("tertiary");
}

RgbColor nextUnusedCustomColor(const QVector<RgbColor> &existing, const ThemeRoles &roles) {
    for (const RgbColor &c : roles.palette) {
        if (!existing.contains(c))
            return c;
    }
    static const QVector<RgbColor> fallbacks = {
        {0xE6, 0x95, 0xFF}, {0x00, 0xE5, 0xFF}, {0xFF, 0x6D, 0x79},
        {0xA3, 0xE7, 0x78}, {0xFF, 0xCD, 0x69}, {0x8E, 0xA6, 0xFF},
    };
    for (const RgbColor &c : fallbacks) {
        if (!existing.contains(c))
            return c;
    }
    return roles.tertiary;
}

QVariantMap deviceInfoToMap(const RgbDeviceInfo &d,
                            EffectId globalEffect,
                            const ThemeRoles &themeRoles,
                            const QStringList &globalThemeKeys) {
    QVariantList zoneList;
    for (int i = 0; i < d.zones.size(); ++i) {
        const auto &z = d.zones[i];
        zoneList.append(QVariantMap{
            {QStringLiteral("index"), i},
            {QStringLiteral("id"), z.id},
            {QStringLiteral("name"), z.name},
            {QStringLiteral("ledCount"), z.ledCount},
            {QStringLiteral("minLeds"), z.minLeds},
            {QStringLiteral("maxLeds"), z.maxLeds},
            {QStringLiteral("resizable"), z.resizable},
        });
    }

    const SymphonyAssignment sym = defaultSymphonyForCategory(d.category);
    const EffectId effectiveEff = !d.enabled
                                      ? EffectId::Off
                                      : (!d.syncWithGlobal
                                             ? d.deviceEffect
                                             : (globalEffect == EffectId::ThemeSymphony ? sym.effect : globalEffect));
    const ThemeRole effectiveRole = !d.syncWithGlobal
                                        ? d.themeRole
                                        : (globalEffect == EffectId::ThemeSymphony ? sym.role : ThemeRole::Accent);

    QStringList shownThemeKeys = d.themeColorKeys;
    if (d.syncWithGlobal && globalEffect == EffectId::ThemeSymphony) {
        shownThemeKeys = sym.themeKeys;
        if (globalThemeKeys.size() == 1) {
            shownThemeKeys = shownThemeKeys.mid(0, 1);
        } else if (globalThemeKeys.size() > 2) {
            for (int i = 2; i < globalThemeKeys.size(); ++i)
                shownThemeKeys.append(globalThemeKeys[i]);
        }
    }
    const QVariantList devColors = buildActiveColorsList(
        d.syncWithGlobal ? ColorSource::Theme : d.colorSource,
        shownThemeKeys,
        d.customColors,
        themeRoles);

    return QVariantMap{
        {QStringLiteral("id"), d.id},
        {QStringLiteral("name"), d.name},
        {QStringLiteral("vendor"), d.vendor},
        {QStringLiteral("driver"), d.driver},
        {QStringLiteral("category"), categoryKey(d.category)},
        {QStringLiteral("transport"), d.transport},
        {QStringLiteral("location"), d.location},
        {QStringLiteral("firmware"), d.firmware},
        {QStringLiteral("serial"), d.serial},
        {QStringLiteral("totalLeds"), d.totalLeds()},
        {QStringLiteral("autoConfigured"), d.autoConfigured},
        {QStringLiteral("enabled"), d.enabled},
        {QStringLiteral("syncWithGlobal"), d.syncWithGlobal},
        {QStringLiteral("deviceEffect"), static_cast<int>(d.deviceEffect)},
        {QStringLiteral("deviceEffectKey"), effectIdToString(d.deviceEffect)},
        {QStringLiteral("effectiveEffect"), static_cast<int>(effectiveEff)},
        {QStringLiteral("effectiveEffectKey"), effectIdToString(effectiveEff)},
        {QStringLiteral("colorSource"), colorSourceToString(d.colorSource)},
        {QStringLiteral("themeRole"), themeRoleToString(d.themeRole)},
        {QStringLiteral("effectiveThemeRole"), themeRoleToString(effectiveRole)},
        {QStringLiteral("symphonyEffectKey"), effectIdToString(sym.effect)},
        {QStringLiteral("symphonyRole"), themeRoleToString(sym.role)},
        {QStringLiteral("customColor"), d.customColor.toHex()},
        {QStringLiteral("customSecondaryColor"), d.customSecondaryColor.toHex()},
        {QStringLiteral("activeColors"), devColors},
        {QStringLiteral("deviceSpeed"), d.deviceSpeed},
        {QStringLiteral("previewColor"), d.previewColor.toHex()},
        {QStringLiteral("writeOk"), d.writeOk},
        {QStringLiteral("lastError"), d.lastError},
        {QStringLiteral("zones"), zoneList},
    };
}

} // namespace

Backend::Backend(Theme *theme,
                 std::unique_ptr<HardwareScanner> scanner,
                 const QString &configDirOverride,
                 bool autoScan,
                 bool headlessMode,
                 bool dryRun,
                 bool enableDaemonClient,
                 QObject *parent)
    : QObject(parent)
    , m_theme(theme)
    , m_scanner(scanner ? std::move(scanner) : std::make_unique<LinuxHardwareScanner>())
    , m_configDir(configDirOverride.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                      : configDirOverride)
    , m_statusFilePath(configDirOverride.isEmpty() && !dryRun ? defaultStatusFilePath() : QString())
    , m_headlessMode(headlessMode)
    , m_dryRun(dryRun) {
    m_phaseClock.start();
    // Sync theme palette BEFORE loadConfig so built-in default profiles inherit live theme colors.
    syncThemeColors();
    loadConfig();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDebounceMs);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] {
        saveConfig();
        writeStatusFileNow();
    });

    if (m_theme) {
        connect(m_theme, &Theme::changed, this, [this] {
            syncThemeColors();
            emit themePaletteChanged();
            if (!m_remoteMode) {
                if (m_effect == EffectId::ThemeSync || m_effect == EffectId::ThemeSymphony || m_useThemeColors) {
                    emit lightingChanged();
                    scheduleHardwarePush();
                    writeStatusFileNow();
                }
            }
        });
    }

    // In real GUI mode, attach to a running `kira-rgb daemon` when available to avoid bus contention.
    if (enableDaemonClient && !m_headlessMode && !m_dryRun && configDirOverride.isEmpty()) {
        if (tryConnectDaemon())
            return;
    }

    if (!m_headlessMode) {
        m_worker = new QObject();
        m_worker->moveToThread(&m_workerThread);
        connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
        m_workerThread.start();

        m_animTimer.setInterval(kAnimFrameMs);
        connect(&m_animTimer, &QTimer::timeout, this, [this] {
            advanceAnimationPhase();
            scheduleHardwarePush();
        });

        m_keepAliveTimer.setInterval(kKeepAliveTickMs);
        connect(&m_keepAliveTimer, &QTimer::timeout, this, [this] {
            if (m_shuttingDown.load() || m_scanning || m_dryRun)
                return;
            QMetaObject::invokeMethod(m_worker, [this] {
                QMutexLocker lock(&m_hwMutex);
                for (auto &dev : m_devices) {
                    if (m_shuttingDown.load())
                        break;
                    dev->keepAlive();
                }
            }, Qt::QueuedConnection);
        });
        m_keepAliveTimer.start();

        if (autoScan)
            scanHardware();
    }
}

Backend::~Backend() {
    m_shuttingDown.store(true);
    m_animTimer.stop();
    m_keepAliveTimer.stop();
    if (m_remoteSocket) {
        m_remoteSocket->disconnect(this);
        m_remoteSocket->close();
    }
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        if (!m_remoteMode)
            saveConfig();
    }
    if (m_workerThread.isRunning()) {
        m_workerThread.quit();
        m_workerThread.wait();
    }
}

bool Backend::tryConnectDaemon() {
    const QString sockPath = defaultDaemonSocketPath();
    QJsonObject initialResp;
    if (!daemonSendRequest(sockPath, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("state")}}, &initialResp, nullptr, 400))
        return false;
    if (!initialResp.value(QStringLiteral("ok")).toBool())
        return false;

    m_remoteSocket = new QLocalSocket(this);
    m_remoteSocket->connectToServer(sockPath);
    if (!m_remoteSocket->waitForConnected(400)) {
        m_remoteSocket->deleteLater();
        m_remoteSocket = nullptr;
        return false;
    }

    m_remoteMode = true;
    applyRemoteState(initialResp.value(QStringLiteral("state")).toObject());

    connect(m_remoteSocket, &QLocalSocket::readyRead, this, [this] {
        m_remoteBuffer.append(m_remoteSocket->readAll());
        while (true) {
            const int nl = m_remoteBuffer.indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray line = m_remoteBuffer.left(nl).trimmed();
            m_remoteBuffer.remove(0, nl + 1);
            if (line.isEmpty())
                continue;
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject())
                continue;
            const QJsonObject obj = doc.object();
            const QString ev = obj.value(QStringLiteral("event")).toString();
            if (ev == QStringLiteral("preview")) {
                applyRemotePreview(obj);
            } else if (ev == QStringLiteral("state") || obj.contains(QStringLiteral("state"))) {
                applyRemoteState(obj.value(QStringLiteral("state")).toObject());
            }
        }
    });

    connect(m_remoteSocket, &QLocalSocket::disconnected, this, [this] {
        if (m_shuttingDown.load())
            return;
        m_remoteMode = false;
        emit daemonConnectedChanged();
    });

    emit daemonConnectedChanged();
    return true;
}

void Backend::sendDaemonCommand(const QJsonObject &cmd) {
    if (!m_remoteSocket || m_remoteSocket->state() != QLocalSocket::ConnectedState)
        return;
    QByteArray line = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_remoteSocket->write(line);
    m_remoteSocket->flush();
}

void Backend::applyRemoteState(const QJsonObject &s) {
    if (s.isEmpty())
        return;
    m_effect = effectIdFromString(s.value(QStringLiteral("effect")).toString());
    if (m_effect != EffectId::Off)
        m_lastOnEffect = m_effect;
    m_useThemeColors = s.value(QStringLiteral("useThemeColors")).toBool(true);
    bool ok = false;
    const RgbColor p = RgbColor::fromHex(s.value(QStringLiteral("primaryColor")).toString(), m_primary, &ok);
    if (ok) m_primary = p;
    const RgbColor sec = RgbColor::fromHex(s.value(QStringLiteral("secondaryColor")).toString(), m_secondary, &ok);
    if (ok) m_secondary = sec;
    m_brightness = qBound(0, s.value(QStringLiteral("brightness")).toInt(m_brightness), 100);
    m_speed = qBound(1, s.value(QStringLiteral("speed")).toInt(m_speed), 100);
    m_scanTimeMs = s.value(QStringLiteral("scanTimeMs")).toInt(m_scanTimeMs);
    m_remoteTotalLeds = s.value(QStringLiteral("totalLeds")).toInt(0);

    m_remoteDevices = s.value(QStringLiteral("devices")).toArray().toVariantList();
    m_remoteDiagnostics = s.value(QStringLiteral("diagnostics")).toArray().toVariantList();
    m_remoteProfiles = s.value(QStringLiteral("profiles")).toArray().toVariantList();
    m_remoteActiveColors = s.value(QStringLiteral("activeColors")).toArray().toVariantList();
    m_deviceErrors = s.value(QStringLiteral("deviceErrors")).toObject().toVariantMap();

    QVariantMap previews;
    for (const auto &v : m_remoteDevices) {
        const auto m = v.toMap();
        previews.insert(m.value(QStringLiteral("id")).toString(), m.value(QStringLiteral("previewColor")).toString());
    }
    m_previewColors = std::move(previews);

    if (m_selectedDeviceIndex > m_remoteDevices.size()) {
        m_selectedDeviceIndex = 0;
        emit selectedDeviceIndexChanged();
    }

    emit lightingChanged();
    emit devicesChanged();
    emit previewColorsChanged();
    emit diagnosticsChanged();
    emit profilesChanged();
    emit scanningChanged();
}

void Backend::applyRemotePreview(const QJsonObject &msg) {
    m_previewColors = msg.value(QStringLiteral("previewColors")).toObject().toVariantMap();
    m_deviceErrors = msg.value(QStringLiteral("deviceErrors")).toObject().toVariantMap();
    emit previewColorsChanged();
}

QString Backend::configPath() const {
    return QDir(m_configDir).filePath(QStringLiteral("config.json"));
}

void Backend::setStaticThemeRoles(const ThemeRoles &roles) {
    m_themeRoles = roles;
}

void Backend::setStaticThemeColors(const RgbColor &accent, const RgbColor &secondary) {
    m_themeRoles.accent = accent;
    m_themeRoles.secondary = secondary;
    if (m_themeRoles.palette.isEmpty())
        m_themeRoles.palette = {accent, secondary, m_themeRoles.tertiary};
}

void Backend::syncThemeColors() {
    if (!m_theme) {
        m_themeRoles = deriveThemeRoles({});
        return;
    }
    const QVariantMap raw = m_theme->colors();
    QHash<QString, QColor> colorMap;
    for (auto it = raw.begin(); it != raw.end(); ++it)
        colorMap.insert(it.key(), it.value().value<QColor>());
    colorMap.insert(QStringLiteral("accent"), m_theme->accent());
    m_themeRoles = deriveThemeRoles(colorMap);
}

QVariantList Backend::devices() const {
    if (m_remoteMode)
        return m_remoteDevices;
    QVariantList out;
    out.reserve(m_deviceSnapshots.size());
    for (const auto &d : m_deviceSnapshots)
        out.append(deviceInfoToMap(d, m_effect, m_themeRoles, m_themeColorKeys));
    return out;
}

QVariantList Backend::diagnostics() const {
    if (m_remoteMode)
        return m_remoteDiagnostics;
    QVariantList out;
    out.reserve(m_configDiagnostics.size() + m_diagnostics.size());
    auto appendList = [&](const QVector<HardwareDiagnostic> &list) {
        for (const auto &d : list) {
            out.append(QVariantMap{
                {QStringLiteral("severity"), d.severity},
                {QStringLiteral("source"), d.source},
                {QStringLiteral("message"), d.message},
                {QStringLiteral("hint"), d.hint},
            });
        }
    };
    appendList(m_configDiagnostics);
    appendList(m_diagnostics);
    return out;
}

QVariantList Backend::profiles() const {
    if (m_remoteMode)
        return m_remoteProfiles;
    QVariantList out;
    out.reserve(m_profiles.size());
    for (const auto &p : m_profiles) {
        out.append(QVariantMap{
            {QStringLiteral("name"), p.name},
            {QStringLiteral("effect"), static_cast<int>(p.effect)},
            {QStringLiteral("effectKey"), effectIdToString(p.effect)},
            {QStringLiteral("useThemeColors"), p.useThemeColors},
            {QStringLiteral("primaryColor"), p.primary.toHex()},
            {QStringLiteral("secondaryColor"), p.secondary.toHex()},
            {QStringLiteral("brightness"), p.brightness},
            {QStringLiteral("speed"), p.speed},
        });
    }
    return out;
}

QVariantList Backend::themePaletteSwatches() const {
    QVariantList out;
    auto push = [&](const QString &label, const QColor &c) {
        if (!c.isValid())
            return;
        const QString hex = c.name(QColor::HexRgb).toUpper();
        for (const auto &existing : out) {
            if (existing.toMap().value(QStringLiteral("hex")).toString() == hex)
                return;
        }
        out.append(QVariantMap{
            {QStringLiteral("label"), label},
            {QStringLiteral("hex"), hex},
        });
    };

    push(QStringLiteral("Primary"), m_themeRoles.accent.toQColor());
    push(QStringLiteral("Secondary"), m_themeRoles.secondary.toQColor());
    push(QStringLiteral("Tertiary"), m_themeRoles.tertiary.toQColor());

    if (m_theme) {
        const QVariantMap colors = m_theme->colors();
        push(QStringLiteral("Cyan"), colors.value(QStringLiteral("cyan")).value<QColor>());
        push(QStringLiteral("Blue"), colors.value(QStringLiteral("blue")).value<QColor>());
        push(QStringLiteral("Magenta"), colors.value(QStringLiteral("magenta")).value<QColor>());
        push(QStringLiteral("Green"), colors.value(QStringLiteral("green")).value<QColor>());
        push(QStringLiteral("Orange"), colors.value(QStringLiteral("orange")).value<QColor>());
        push(QStringLiteral("Red"), colors.value(QStringLiteral("red")).value<QColor>());
        push(QStringLiteral("Yellow"), colors.value(QStringLiteral("yellow")).value<QColor>());
    }
    push(QStringLiteral("Synthwave"), QColor(QStringLiteral("#FF00FF")));
    push(QStringLiteral("Electric"), QColor(QStringLiteral("#00E5FF")));
    push(QStringLiteral("Pure White"), QColor(QStringLiteral("#FFFFFF")));
    return out;
}

QVariantList Backend::activeColors() const {
    if (m_remoteMode && !m_remoteActiveColors.isEmpty())
        return m_remoteActiveColors;
    return buildActiveColorsList(m_useThemeColors ? ColorSource::Theme : ColorSource::Custom,
                                 m_themeColorKeys,
                                 m_customColors,
                                 m_themeRoles);
}

QVariantList Backend::availableThemeColors() const {
    QVariantList out;
    for (const QString &key : m_themeRoles.orderedKeys) {
        const RgbColor c = resolveThemeKey(m_themeRoles, key);
        out.append(QVariantMap{
            {QStringLiteral("key"), key},
            {QStringLiteral("hex"), c.toHex()},
        });
    }
    return out;
}

int Backend::deviceCount() const {
    return m_remoteMode ? m_remoteDevices.size() : m_deviceSnapshots.size();
}

int Backend::totalLeds() const {
    if (m_remoteMode)
        return m_remoteTotalLeds;
    int sum = 0;
    for (const auto &d : m_deviceSnapshots)
        sum += d.totalLeds();
    return sum;
}

QJsonObject Backend::stateJson() const {
    QJsonObject obj;
    obj.insert(QStringLiteral("running"), true);
    obj.insert(QStringLiteral("effect"), activeEffectKey());
    obj.insert(QStringLiteral("effectId"), activeEffect());
    obj.insert(QStringLiteral("lightsOn"), lightsOn());
    obj.insert(QStringLiteral("themeSync"), themeSync());
    obj.insert(QStringLiteral("themeSymphony"), themeSymphony());
    obj.insert(QStringLiteral("useThemeColors"), useThemeColors());
    obj.insert(QStringLiteral("primaryColor"), primaryColor());
    obj.insert(QStringLiteral("secondaryColor"), secondaryColor());
    obj.insert(QStringLiteral("themeAccent"), themeAccentColor());
    obj.insert(QStringLiteral("themeSecondary"), themeSecondaryColor());
    obj.insert(QStringLiteral("themeTertiary"), themeTertiaryColor());
    obj.insert(QStringLiteral("activeColors"), QJsonArray::fromVariantList(activeColors()));
    obj.insert(QStringLiteral("brightness"), brightness());
    obj.insert(QStringLiteral("speed"), speed());
    obj.insert(QStringLiteral("deviceCount"), deviceCount());
    obj.insert(QStringLiteral("totalLeds"), totalLeds());
    obj.insert(QStringLiteral("scanTimeMs"), scanTimeMs());
    obj.insert(QStringLiteral("writeOk"), !hasWriteErrors());
    obj.insert(QStringLiteral("deviceErrors"), QJsonObject::fromVariantMap(deviceErrors()));
    obj.insert(QStringLiteral("devices"), QJsonArray::fromVariantList(devices()));
    obj.insert(QStringLiteral("profiles"), QJsonArray::fromVariantList(profiles()));
    obj.insert(QStringLiteral("diagnostics"), QJsonArray::fromVariantList(diagnostics()));
    return obj;
}

QString Backend::findDeviceId(const QString &query) const {
    const QString needle = query.trimmed();
    if (needle.isEmpty())
        return {};
    if (m_remoteMode) {
        for (const auto &v : m_remoteDevices) {
            const auto m = v.toMap();
            if (m.value(QStringLiteral("id")).toString().compare(needle, Qt::CaseInsensitive) == 0)
                return m.value(QStringLiteral("id")).toString();
        }
        for (const auto &v : m_remoteDevices) {
            const auto m = v.toMap();
            if (m.value(QStringLiteral("name")).toString().contains(needle, Qt::CaseInsensitive))
                return m.value(QStringLiteral("id")).toString();
        }
        return {};
    }
    for (const auto &d : m_deviceSnapshots) {
        if (d.id.compare(needle, Qt::CaseInsensitive) == 0)
            return d.id;
    }
    for (const auto &d : m_deviceSnapshots) {
        if (d.name.contains(needle, Qt::CaseInsensitive))
            return d.id;
    }
    return {};
}

void Backend::setSelectedDeviceIndex(int index) {
    const int clamped = qBound(0, index, deviceCount());
    if (clamped == m_selectedDeviceIndex)
        return;
    m_selectedDeviceIndex = clamped;
    emit selectedDeviceIndexChanged();
}

EffectParams Backend::currentEffectParams() const {
    EffectParams p;
    p.effect = m_effect;
    p.brightness = m_brightness;
    p.speed = m_speed;
    const QVector<RgbColor> stops = resolveActiveColors(
        m_useThemeColors ? ColorSource::Theme : ColorSource::Custom,
        m_themeColorKeys,
        m_customColors,
        m_themeRoles);
    applyColorStops(p, stops, m_themeRoles);
    return p;
}

bool Backend::needsAnimation() const {
    if (m_effect == EffectId::Off)
        return false;
    if (effectIsAnimated(m_effect))
        return true;
    for (const auto &d : m_deviceSnapshots) {
        if (d.enabled && !d.syncWithGlobal && effectIsAnimated(d.deviceEffect))
            return true;
    }
    return false;
}

void Backend::advanceAnimationPhase() {
    const double dtSec = m_phaseClock.restart() / 1000.0;
    if (dtSec <= 0.0 || dtSec >= 5.0)
        return;
    m_animPhase += dtSec * effectSpeedRate(m_speed);
    for (const auto &d : m_deviceSnapshots) {
        if (!d.enabled)
            continue;
        int devSpd = m_speed;
        if (!d.syncWithGlobal) {
            devSpd = d.deviceSpeed;
        } else if (m_effect == EffectId::ThemeSymphony) {
            devSpd = defaultSymphonyForCategory(d.category).speed;
        }
        m_devicePhases[d.id] += dtSec * effectSpeedRate(devSpd);
    }
}

void Backend::updateAnimationTimer() {
    if (m_headlessMode || m_shuttingDown.load() || m_remoteMode)
        return;
    if (needsAnimation() && !m_deviceSnapshots.isEmpty()) {
        if (!m_animTimer.isActive()) {
            m_phaseClock.restart();
            m_animTimer.start();
        }
    } else {
        m_animTimer.stop();
    }
}

void Backend::loadConfig() {
    m_profiles.clear();
    m_savedOverrides.clear();
    m_configDiagnostics.clear();

    QFile file(configPath());
    bool hasExplicitProfilesKey = false;

    if (file.open(QIODevice::ReadOnly)) {
        QJsonParseError parseErr{};
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            m_configDiagnostics.append({
                QStringLiteral("warning"),
                QStringLiteral("Configuration (%1)").arg(configPath()),
                QStringLiteral("Saved configuration could not be parsed (%1); using defaults.").arg(parseErr.errorString()),
                QStringLiteral("Saving any lighting change will write a clean configuration file."),
            });
        } else {
            const QJsonObject root = doc.object();
            if (root.contains(QStringLiteral("effect"))) {
                bool ok = false;
                const EffectId parsed = effectIdFromString(root.value(QStringLiteral("effect")).toString(), &ok);
                if (ok) {
                    m_effect = parsed;
                    if (m_effect != EffectId::Off)
                        m_lastOnEffect = m_effect;
                }
            }
            if (root.contains(QStringLiteral("lastOnEffect"))) {
                bool ok = false;
                const EffectId parsed = effectIdFromString(root.value(QStringLiteral("lastOnEffect")).toString(), &ok);
                if (ok && parsed != EffectId::Off)
                    m_lastOnEffect = parsed;
            }
            m_useThemeColors = root.value(QStringLiteral("useThemeColors")).toBool(true);
            m_primary = RgbColor::fromHex(root.value(QStringLiteral("primaryColor")).toString(), m_primary);
            m_secondary = RgbColor::fromHex(root.value(QStringLiteral("secondaryColor")).toString(), m_secondary);
            if (root.contains(QStringLiteral("themeColorKeys")) && root.value(QStringLiteral("themeColorKeys")).isArray()) {
                QStringList loaded;
                for (const auto &v : root.value(QStringLiteral("themeColorKeys")).toArray()) {
                    const QString k = v.toString().trimmed();
                    if (!k.isEmpty() && loaded.size() < kMaxColorStops)
                        loaded.append(k);
                }
                if (!loaded.isEmpty())
                    m_themeColorKeys = loaded;
            }
            if (root.contains(QStringLiteral("customColors")) && root.value(QStringLiteral("customColors")).isArray()) {
                QVector<RgbColor> loaded;
                for (const auto &v : root.value(QStringLiteral("customColors")).toArray()) {
                    bool ok = false;
                    const RgbColor c = RgbColor::fromHex(v.toString(), {}, &ok);
                    if (ok && loaded.size() < kMaxColorStops)
                        loaded.append(c);
                }
                if (!loaded.isEmpty()) {
                    m_customColors = loaded;
                    m_primary = m_customColors[0];
                    if (m_customColors.size() >= 2)
                        m_secondary = m_customColors[1];
                }
            } else {
                m_customColors = {m_primary, m_secondary};
            }
            m_brightness = qBound(0, root.value(QStringLiteral("brightness")).toInt(100), 100);
            m_speed = qBound(1, root.value(QStringLiteral("speed")).toInt(50), 100);

            const QJsonObject devsObj = root.value(QStringLiteral("devices")).toObject();
            for (auto it = devsObj.begin(); it != devsObj.end(); ++it) {
                const QJsonObject dObj = it.value().toObject();
                SavedDeviceOverride ov;
                if (dObj.contains(QStringLiteral("enabled"))) {
                    ov.hasEnabled = true;
                    ov.enabled = dObj.value(QStringLiteral("enabled")).toBool(true);
                }
                if (dObj.contains(QStringLiteral("syncWithGlobal"))) {
                    ov.hasSync = true;
                    ov.syncWithGlobal = dObj.value(QStringLiteral("syncWithGlobal")).toBool(true);
                }
                if (dObj.contains(QStringLiteral("deviceEffect"))) {
                    bool ok = false;
                    const EffectId eff = effectIdFromString(dObj.value(QStringLiteral("deviceEffect")).toString(), &ok);
                    if (ok) {
                        ov.hasEffect = true;
                        ov.effect = eff;
                    }
                }
                if (dObj.contains(QStringLiteral("colorSource"))) {
                    bool ok = false;
                    const ColorSource src = colorSourceFromString(dObj.value(QStringLiteral("colorSource")).toString(), &ok);
                    if (ok) {
                        ov.hasColorSource = true;
                        ov.colorSource = src;
                    }
                }
                if (dObj.contains(QStringLiteral("themeRole"))) {
                    bool ok = false;
                    const ThemeRole role = themeRoleFromString(dObj.value(QStringLiteral("themeRole")).toString(), &ok);
                    if (ok) {
                        ov.hasThemeRole = true;
                        ov.themeRole = role;
                    }
                }
                if (dObj.contains(QStringLiteral("themeColorKeys")) && dObj.value(QStringLiteral("themeColorKeys")).isArray()) {
                    QStringList loaded;
                    for (const auto &v : dObj.value(QStringLiteral("themeColorKeys")).toArray()) {
                        const QString k = v.toString().trimmed();
                        if (!k.isEmpty() && loaded.size() < kMaxColorStops)
                            loaded.append(k);
                    }
                    if (!loaded.isEmpty()) {
                        ov.hasThemeKeys = true;
                        ov.themeColorKeys = loaded;
                    }
                }
                if (dObj.contains(QStringLiteral("customColor"))) {
                    ov.hasCustomColor = true;
                    ov.customColor = RgbColor::fromHex(dObj.value(QStringLiteral("customColor")).toString(), {255, 0, 255});
                }
                if (dObj.contains(QStringLiteral("customSecondaryColor"))) {
                    ov.hasCustomSecondary = true;
                    ov.customSecondary = RgbColor::fromHex(dObj.value(QStringLiteral("customSecondaryColor")).toString(), {255, 255, 0});
                }
                if (dObj.contains(QStringLiteral("customColors")) && dObj.value(QStringLiteral("customColors")).isArray()) {
                    QVector<RgbColor> loaded;
                    for (const auto &v : dObj.value(QStringLiteral("customColors")).toArray()) {
                        bool ok = false;
                        const RgbColor c = RgbColor::fromHex(v.toString(), {}, &ok);
                        if (ok && loaded.size() < kMaxColorStops)
                            loaded.append(c);
                    }
                    if (!loaded.isEmpty()) {
                        ov.hasCustomColors = true;
                        ov.customColors = loaded;
                    }
                }
                if (dObj.contains(QStringLiteral("deviceSpeed"))) {
                    ov.hasSpeed = true;
                    ov.speed = qBound(1, dObj.value(QStringLiteral("deviceSpeed")).toInt(50), 100);
                }
                const QJsonObject zonesObj = dObj.value(QStringLiteral("zones")).toObject();
                for (auto zit = zonesObj.begin(); zit != zonesObj.end(); ++zit)
                    ov.zoneSizes.insert(zit.key(), zit.value().toInt());
                m_savedOverrides.insert(it.key(), ov);
            }

            if (root.contains(QStringLiteral("profiles")) && root.value(QStringLiteral("profiles")).isArray()) {
                hasExplicitProfilesKey = true;
                const QJsonArray profArr = root.value(QStringLiteral("profiles")).toArray();
                for (const auto &v : profArr) {
                    const QJsonObject po = v.toObject();
                    LightingProfile lp;
                    lp.name = po.value(QStringLiteral("name")).toString().trimmed();
                    if (lp.name.isEmpty())
                        continue;
                    lp.effect = effectIdFromString(po.value(QStringLiteral("effect")).toString());
                    lp.useThemeColors = po.value(QStringLiteral("useThemeColors")).toBool(true);
                    lp.primary = RgbColor::fromHex(po.value(QStringLiteral("primaryColor")).toString(), {255, 0, 255});
                    lp.secondary = RgbColor::fromHex(po.value(QStringLiteral("secondaryColor")).toString(), {255, 255, 0});
                    lp.customColors = {lp.primary, lp.secondary};
                    if (po.contains(QStringLiteral("themeColorKeys")) && po.value(QStringLiteral("themeColorKeys")).isArray()) {
                        QStringList loaded;
                        for (const auto &kv : po.value(QStringLiteral("themeColorKeys")).toArray())
                            if (!kv.toString().trimmed().isEmpty())
                                loaded.append(kv.toString().trimmed());
                        if (!loaded.isEmpty())
                            lp.themeColorKeys = loaded;
                    }
                    if (po.contains(QStringLiteral("customColors")) && po.value(QStringLiteral("customColors")).isArray()) {
                        QVector<RgbColor> loaded;
                        for (const auto &cv : po.value(QStringLiteral("customColors")).toArray()) {
                            bool ok = false;
                            const RgbColor c = RgbColor::fromHex(cv.toString(), {}, &ok);
                            if (ok)
                                loaded.append(c);
                        }
                        if (!loaded.isEmpty())
                            lp.customColors = loaded;
                    }
                    lp.brightness = qBound(0, po.value(QStringLiteral("brightness")).toInt(100), 100);
                    lp.speed = qBound(1, po.value(QStringLiteral("speed")).toInt(50), 100);
                    m_profiles.append(lp);
                }
            }
        }
    }

    if (!hasExplicitProfilesKey && m_profiles.isEmpty()) {
        const QStringList twoTheme = {QStringLiteral("accent"), QStringLiteral("secondary")};
        m_profiles = {
            {QStringLiteral("Theme Symphony"), EffectId::ThemeSymphony, true, m_themeRoles.accent, m_themeRoles.secondary, twoTheme, {m_themeRoles.accent, m_themeRoles.secondary}, 100, 48},
            {QStringLiteral("Omarchy Solid"), EffectId::ThemeSync, true, m_themeRoles.accent, m_themeRoles.secondary, twoTheme, {m_themeRoles.accent, m_themeRoles.secondary}, 100, 50},
            {QStringLiteral("Lights Off"), EffectId::Off, true, {0, 0, 0}, {0, 0, 0}, twoTheme, {{0, 0, 0}, {0, 0, 0}}, 100, 50},
            {QStringLiteral("Aurora Borealis"), EffectId::Aurora, true, m_themeRoles.accent, m_themeRoles.secondary, twoTheme, {m_themeRoles.accent, m_themeRoles.secondary}, 100, 42},
            {QStringLiteral("Synthwave"), EffectId::Runway, false, {255, 0, 255}, {255, 255, 0}, twoTheme, {{255, 0, 255}, {255, 255, 0}}, 100, 45},
        };
    }
}

void Backend::scheduleConfigSave() {
    if (m_dryRun || m_remoteMode)
        return;
    if (m_headlessMode) {
        saveConfig();
        writeStatusFileNow();
    } else {
        m_saveTimer.start();
    }
}

void Backend::saveConfigNow() {
    if (m_dryRun || m_remoteMode)
        return;
    m_saveTimer.stop();
    saveConfig();
    writeStatusFileNow();
}

void Backend::writeStatusFileNow() const {
    if (m_dryRun || m_remoteMode || m_statusFilePath.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_statusFilePath).absolutePath());
    QSaveFile file(m_statusFilePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(stateJson()).toJson(QJsonDocument::Compact));
    file.commit();
}

void Backend::saveConfig() const {
    if (m_dryRun || m_remoteMode)
        return;
    QDir().mkpath(m_configDir);

    QJsonObject root;
    root.insert(QStringLiteral("effect"), effectIdToString(m_effect));
    root.insert(QStringLiteral("lastOnEffect"), effectIdToString(m_lastOnEffect));
    root.insert(QStringLiteral("useThemeColors"), m_useThemeColors);
    root.insert(QStringLiteral("primaryColor"), m_primary.toHex());
    root.insert(QStringLiteral("secondaryColor"), m_secondary.toHex());
    QJsonArray themeKeysArr;
    for (const QString &k : m_themeColorKeys)
        themeKeysArr.append(k);
    root.insert(QStringLiteral("themeColorKeys"), themeKeysArr);
    QJsonArray customColsArr;
    for (const RgbColor &c : m_customColors)
        customColsArr.append(c.toHex());
    root.insert(QStringLiteral("customColors"), customColsArr);
    root.insert(QStringLiteral("brightness"), m_brightness);
    root.insert(QStringLiteral("speed"), m_speed);

    QJsonObject devsObj;
    for (auto it = m_savedOverrides.begin(); it != m_savedOverrides.end(); ++it) {
        QJsonObject dObj;
        const auto &ov = it.value();
        if (ov.hasEnabled)
            dObj.insert(QStringLiteral("enabled"), ov.enabled);
        if (ov.hasSync)
            dObj.insert(QStringLiteral("syncWithGlobal"), ov.syncWithGlobal);
        if (ov.hasEffect)
            dObj.insert(QStringLiteral("deviceEffect"), effectIdToString(ov.effect));
        if (ov.hasColorSource)
            dObj.insert(QStringLiteral("colorSource"), colorSourceToString(ov.colorSource));
        if (ov.hasThemeRole)
            dObj.insert(QStringLiteral("themeRole"), themeRoleToString(ov.themeRole));
        if (ov.hasThemeKeys) {
            QJsonArray arr;
            for (const QString &k : ov.themeColorKeys)
                arr.append(k);
            dObj.insert(QStringLiteral("themeColorKeys"), arr);
        }
        if (ov.hasCustomColor)
            dObj.insert(QStringLiteral("customColor"), ov.customColor.toHex());
        if (ov.hasCustomSecondary)
            dObj.insert(QStringLiteral("customSecondaryColor"), ov.customSecondary.toHex());
        if (ov.hasCustomColors) {
            QJsonArray arr;
            for (const RgbColor &c : ov.customColors)
                arr.append(c.toHex());
            dObj.insert(QStringLiteral("customColors"), arr);
        }
        if (ov.hasSpeed)
            dObj.insert(QStringLiteral("deviceSpeed"), ov.speed);
        if (!ov.zoneSizes.isEmpty()) {
            QJsonObject zonesObj;
            for (auto zit = ov.zoneSizes.begin(); zit != ov.zoneSizes.end(); ++zit)
                zonesObj.insert(zit.key(), zit.value());
            dObj.insert(QStringLiteral("zones"), zonesObj);
        }
        devsObj.insert(it.key(), dObj);
    }
    root.insert(QStringLiteral("devices"), devsObj);

    QJsonArray profArr;
    for (const auto &p : m_profiles) {
        QJsonObject po;
        po.insert(QStringLiteral("name"), p.name);
        po.insert(QStringLiteral("effect"), effectIdToString(p.effect));
        po.insert(QStringLiteral("useThemeColors"), p.useThemeColors);
        po.insert(QStringLiteral("primaryColor"), p.primary.toHex());
        po.insert(QStringLiteral("secondaryColor"), p.secondary.toHex());
        QJsonArray ptk;
        for (const QString &k : p.themeColorKeys) ptk.append(k);
        po.insert(QStringLiteral("themeColorKeys"), ptk);
        QJsonArray pcc;
        for (const RgbColor &c : p.customColors) pcc.append(c.toHex());
        po.insert(QStringLiteral("customColors"), pcc);
        po.insert(QStringLiteral("brightness"), p.brightness);
        po.insert(QStringLiteral("speed"), p.speed);
        profArr.append(po);
    }
    root.insert(QStringLiteral("profiles"), profArr);

    QSaveFile file(configPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.commit();
}

void Backend::applySavedOverridesLocked(const QMap<QString, SavedDeviceOverride> &overrides) {
    for (auto &dev : m_devices) {
        auto &info = dev->info();
        const auto it = overrides.constFind(info.id);
        if (it == overrides.constEnd())
            continue;
        if (it->hasEnabled)
            info.enabled = it->enabled;
        if (it->hasSync)
            info.syncWithGlobal = it->syncWithGlobal;
        if (it->hasEffect)
            info.deviceEffect = it->effect;
        if (it->hasColorSource)
            info.colorSource = it->colorSource;
        if (it->hasThemeRole)
            info.themeRole = it->themeRole;
        if (it->hasThemeKeys && !it->themeColorKeys.isEmpty())
            info.themeColorKeys = it->themeColorKeys;
        if (it->hasCustomColor)
            info.customColor = it->customColor;
        if (it->hasCustomSecondary)
            info.customSecondaryColor = it->customSecondary;
        if (it->hasCustomColors && !it->customColors.isEmpty()) {
            info.customColors = it->customColors;
            info.customColor = info.customColors[0];
            if (info.customColors.size() >= 2)
                info.customSecondaryColor = info.customColors[1];
        } else if (it->hasCustomColor || it->hasCustomSecondary) {
            info.customColors = {info.customColor, info.customSecondaryColor};
        }
        if (it->hasSpeed)
            info.deviceSpeed = it->speed;
        for (int z = 0; z < info.zones.size(); ++z) {
            const auto zit = it->zoneSizes.constFind(info.zones[z].id);
            if (zit != it->zoneSizes.constEnd() && info.zones[z].resizable) {
                dev->resizeZone(z, zit.value());
            }
        }
    }
}

Backend::FrameReport Backend::applyFrameNowLocked(const EffectParams &params,
                                                  const ThemeRoles &themeRoles,
                                                  bool useThemeColors,
                                                  const QStringList &globalThemeKeys,
                                                  const QVector<RgbColor> &globalCustomColors,
                                                  const QMap<QString, SavedDeviceOverride> &overrides,
                                                  double globalPhase,
                                                  const QMap<QString, double> &devicePhases) {
    FrameReport report;
    applySavedOverridesLocked(overrides);

    for (size_t idx = 0; idx < m_devices.size(); ++idx) {
        if (m_shuttingDown.load())
            break;

        auto &dev = m_devices[idx];
        auto &info = dev->info();
        const int ledCount = info.totalLeds();
        if (ledCount <= 0)
            continue;

        const uint32_t seed = stableSeed(info.id) ^ static_cast<uint32_t>(idx * 37u);
        const double devPhase = devicePhases.value(info.id, globalPhase);

        QVector<RgbColor> frame;
        if (!info.enabled || params.effect == EffectId::Off) {
            frame.fill({0, 0, 0}, ledCount);
        } else if (!info.syncWithGlobal) {
            EffectParams devParams;
            devParams.effect = info.deviceEffect;
            devParams.brightness = params.brightness;
            devParams.speed = info.deviceSpeed;
            devParams.deviceSeed = seed;
            const QVector<RgbColor> stops = resolveActiveColors(
                info.colorSource, info.themeColorKeys, info.customColors, themeRoles);
            applyColorStops(devParams, stops, themeRoles);
            frame = renderEffectPhase(ledCount, devPhase, devParams);
        } else if (params.effect == EffectId::ThemeSymphony) {
            const SymphonyAssignment sym = defaultSymphonyForCategory(info.category);
            EffectParams devParams;
            devParams.effect = sym.effect;
            devParams.brightness = params.brightness;
            devParams.speed = sym.speed;
            devParams.deviceSeed = seed;
            // Default is 2 colors (Primary + Secondary); if the user added or removed global theme colors, honor them.
            QStringList symKeys = sym.themeKeys;
            if (globalThemeKeys.size() == 1) {
                symKeys = symKeys.mid(0, 1);
            } else if (globalThemeKeys.size() > 2) {
                for (int i = 2; i < globalThemeKeys.size(); ++i)
                    symKeys.append(globalThemeKeys[i]);
            }
            const QVector<RgbColor> stops = resolveActiveColors(ColorSource::Theme, symKeys, {}, themeRoles);
            applyColorStops(devParams, stops, themeRoles);
            frame = renderEffectPhase(ledCount, devPhase, devParams);
        } else {
            EffectParams devParams = params;
            devParams.deviceSeed = seed;
            if (params.effect == EffectId::ThemeSync) {
                applyColorStops(devParams, {themeRoles.accent}, themeRoles);
            } else {
                const QVector<RgbColor> stops = resolveActiveColors(
                    useThemeColors ? ColorSource::Theme : ColorSource::Custom,
                    globalThemeKeys,
                    globalCustomColors,
                    themeRoles);
                applyColorStops(devParams, stops, themeRoles);
            }
            frame = renderEffectPhase(ledCount, globalPhase, devParams);
        }

        info.lastError.clear();
        const bool ok = m_dryRun ? true : dev->applyColors(frame);
        info.writeOk = ok;
        if (ok) {
            info.lastError.clear();
            // Pick a representative visible pixel for animated effects like Rain/Comet/StarryNight.
            RgbColor rep = frame.isEmpty() ? RgbColor{0, 0, 0} : frame.first();
            int bestSum = int(rep.r) + int(rep.g) + int(rep.b);
            for (const auto &px : frame) {
                const int s = int(px.r) + int(px.g) + int(px.b);
                if (s > bestSum) {
                    bestSum = s;
                    rep = px;
                }
            }
            info.previewColor = rep;
            report.previewColors.insert(info.id, info.previewColor.toHex());
        } else {
            if (info.lastError.isEmpty())
                info.lastError = QStringLiteral("Write failed on %1").arg(info.location);
            report.allSucceeded = false;
            report.previewColors.insert(info.id, info.previewColor.toHex());
            report.deviceErrors.insert(info.id, info.lastError);
        }
    }
    return report;
}

void Backend::scanHardwareSync(bool applyImmediately) {
    QElapsedTimer timer;
    timer.start();

    auto scanRes = m_scanner->scan();
    const int elapsed = static_cast<int>(timer.elapsed());
    const EffectParams params = currentEffectParams();
    const ThemeRoles rolesCopy = m_themeRoles;
    const bool useThemeCopy = m_useThemeColors;
    const QStringList themeKeysCopy = m_themeColorKeys;
    const QVector<RgbColor> customColorsCopy = m_customColors;
    const auto overridesCopy = m_savedOverrides;
    const auto devPhasesCopy = m_devicePhases;

    QVector<RgbDeviceInfo> snapshots;
    FrameReport report;
    {
        QMutexLocker lock(&m_hwMutex);
        m_devices = std::move(scanRes.devices);
        applySavedOverridesLocked(overridesCopy);
        if (applyImmediately) {
            report = applyFrameNowLocked(params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, m_animPhase, devPhasesCopy);
        } else {
            for (const auto &dev : m_devices)
                report.previewColors.insert(dev->info().id, dev->info().previewColor.toHex());
        }
        snapshots.reserve(static_cast<int>(m_devices.size()));
        for (const auto &dev : m_devices)
            snapshots.append(dev->info());
    }

    m_deviceSnapshots = std::move(snapshots);
    m_previewColors = std::move(report.previewColors);
    m_deviceErrors = std::move(report.deviceErrors);
    m_diagnostics = std::move(scanRes.diagnostics);
    m_scanTimeMs = elapsed;
    m_scanning = false;
    if (m_selectedDeviceIndex > m_deviceSnapshots.size())
        m_selectedDeviceIndex = 0;

    emit scanningChanged();
    emit devicesChanged();
    emit previewColorsChanged();
    emit diagnosticsChanged();
    emit selectedDeviceIndexChanged();
    updateAnimationTimer();
    writeStatusFileNow();
}

bool Backend::flushHardwareSync() {
    const EffectParams params = currentEffectParams();
    const ThemeRoles rolesCopy = m_themeRoles;
    const bool useThemeCopy = m_useThemeColors;
    const QStringList themeKeysCopy = m_themeColorKeys;
    const QVector<RgbColor> customColorsCopy = m_customColors;
    const auto overridesCopy = m_savedOverrides;
    const auto devPhasesCopy = m_devicePhases;
    FrameReport report;
    {
        QMutexLocker lock(&m_hwMutex);
        report = applyFrameNowLocked(params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, m_animPhase, devPhasesCopy);
        for (int i = 0; i < static_cast<int>(m_devices.size()) && i < m_deviceSnapshots.size(); ++i) {
            m_deviceSnapshots[i].previewColor = m_devices[static_cast<size_t>(i)]->info().previewColor;
            m_deviceSnapshots[i].writeOk = m_devices[static_cast<size_t>(i)]->info().writeOk;
            m_deviceSnapshots[i].lastError = m_devices[static_cast<size_t>(i)]->info().lastError;
        }
    }
    m_previewColors = std::move(report.previewColors);
    m_deviceErrors = std::move(report.deviceErrors);
    emit previewColorsChanged();
    writeStatusFileNow();
    return report.allSucceeded;
}

void Backend::scanHardware() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("scan")}});
        return;
    }
    if (m_headlessMode) {
        scanHardwareSync(true);
        return;
    }
    if (m_scanning || m_shuttingDown.load())
        return;
    m_scanning = true;
    emit scanningChanged();

    const EffectParams params = currentEffectParams();
    const ThemeRoles rolesCopy = m_themeRoles;
    const bool useThemeCopy = m_useThemeColors;
    const QStringList themeKeysCopy = m_themeColorKeys;
    const QVector<RgbColor> customColorsCopy = m_customColors;
    const auto overridesCopy = m_savedOverrides;
    const double phase = m_animPhase;
    const auto devPhasesCopy = m_devicePhases;
    auto locker = std::make_shared<QEventLoopLocker>();

    QMetaObject::invokeMethod(m_worker, [this, params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, phase, devPhasesCopy, locker] {
        QElapsedTimer timer;
        timer.start();
        auto scanRes = m_scanner->scan();
        const int elapsed = static_cast<int>(timer.elapsed());

        QVector<RgbDeviceInfo> snapshots;
        FrameReport report;
        {
            QMutexLocker lock(&m_hwMutex);
            m_devices = std::move(scanRes.devices);
            report = applyFrameNowLocked(params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, phase, devPhasesCopy);
            snapshots.reserve(static_cast<int>(m_devices.size()));
            for (const auto &dev : m_devices)
                snapshots.append(dev->info());
        }

        auto diagnostics = std::move(scanRes.diagnostics);
        QMetaObject::invokeMethod(this, [this, snapshots = std::move(snapshots),
                                         report = std::move(report),
                                         diagnostics = std::move(diagnostics),
                                         elapsed, locker]() mutable {
            m_deviceSnapshots = std::move(snapshots);
            m_previewColors = std::move(report.previewColors);
            m_deviceErrors = std::move(report.deviceErrors);
            m_diagnostics = std::move(diagnostics);
            m_scanTimeMs = elapsed;
            m_scanning = false;
            if (m_selectedDeviceIndex > m_deviceSnapshots.size())
                m_selectedDeviceIndex = 0;

            emit scanningChanged();
            emit devicesChanged();
            emit previewColorsChanged();
            emit diagnosticsChanged();
            emit selectedDeviceIndexChanged();
            updateAnimationTimer();
            writeStatusFileNow();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::scheduleHardwarePush() {
    if (m_headlessMode || m_shuttingDown.load() || m_remoteMode)
        return;
    if (m_pushQueued) {
        m_pushDirty = true;
        return;
    }
    m_pushQueued = true;
    m_pushDirty = false;

    const EffectParams params = currentEffectParams();
    const ThemeRoles rolesCopy = m_themeRoles;
    const bool useThemeCopy = m_useThemeColors;
    const QStringList themeKeysCopy = m_themeColorKeys;
    const QVector<RgbColor> customColorsCopy = m_customColors;
    const auto overridesCopy = m_savedOverrides;
    const double phase = m_animPhase;
    const auto devPhasesCopy = m_devicePhases;
    auto locker = std::make_shared<QEventLoopLocker>();

    QMetaObject::invokeMethod(m_worker, [this, params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, phase, devPhasesCopy, locker] {
        FrameReport report;
        {
            QMutexLocker lock(&m_hwMutex);
            report = applyFrameNowLocked(params, rolesCopy, useThemeCopy, themeKeysCopy, customColorsCopy, overridesCopy, phase, devPhasesCopy);
        }

        QMetaObject::invokeMethod(this, [this, report = std::move(report), locker]() mutable {
            m_pushQueued = false;
            const bool errChanged = (report.deviceErrors != m_deviceErrors);
            m_previewColors = std::move(report.previewColors);
            m_deviceErrors = std::move(report.deviceErrors);
            emit previewColorsChanged();
            if (errChanged)
                writeStatusFileNow();

            if (m_pushDirty && !m_shuttingDown.load()) {
                m_pushDirty = false;
                scheduleHardwarePush();
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::notifyStateUpdated() {
    emit lightingChanged();
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::toggleLights() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("toggle")}});
        return;
    }
    if (m_effect == EffectId::Off) {
        m_effect = (m_lastOnEffect == EffectId::Off) ? EffectId::ThemeSymphony : m_lastOnEffect;
    } else {
        m_lastOnEffect = m_effect;
        m_effect = EffectId::Off;
    }
    notifyStateUpdated();
}

void Backend::lightsOff() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("off")}});
        return;
    }
    if (m_effect != EffectId::Off)
        m_lastOnEffect = m_effect;
    m_effect = EffectId::Off;
    notifyStateUpdated();
}

void Backend::enableThemeSync() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("theme")}});
        return;
    }
    m_effect = EffectId::ThemeSync;
    m_lastOnEffect = EffectId::ThemeSync;
    m_useThemeColors = true;
    notifyStateUpdated();
}

void Backend::enableThemeSymphony() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("symphony")}});
        return;
    }
    m_effect = EffectId::ThemeSymphony;
    m_lastOnEffect = EffectId::ThemeSymphony;
    m_useThemeColors = true;
    notifyStateUpdated();
}

void Backend::setUseThemeColors(bool useTheme) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setUseThemeColors")}, {QStringLiteral("value"), useTheme}});
        return;
    }
    if (m_useThemeColors == useTheme)
        return;
    m_useThemeColors = useTheme;
    emit lightingChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setEffect(int effectIndex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setEffect")}, {QStringLiteral("effect"), effectIndex}});
        return;
    }
    const int clamped = qBound(0, effectIndex, static_cast<int>(EffectId::Plasma));
    const auto eff = static_cast<EffectId>(clamped);
    m_effect = eff;
    if (eff != EffectId::Off)
        m_lastOnEffect = eff;
    if (eff == EffectId::ThemeSync || eff == EffectId::ThemeSymphony)
        m_useThemeColors = true;
    notifyStateUpdated();
}

void Backend::setEffectByName(const QString &name) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setEffect")}, {QStringLiteral("effect"), name}});
        return;
    }
    bool ok = false;
    const EffectId eff = effectIdFromString(name, &ok);
    if (!ok)
        return;
    setEffect(static_cast<int>(eff));
}

void Backend::setPrimaryColor(const QString &hex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setPrimaryColor")}, {QStringLiteral("hex"), hex}});
        return;
    }
    bool ok = false;
    const RgbColor parsed = RgbColor::fromHex(hex, m_primary, &ok);
    if (!ok)
        return;
    m_primary = parsed;
    if (m_customColors.isEmpty())
        m_customColors = {m_primary, m_secondary};
    else
        m_customColors[0] = m_primary;
    m_useThemeColors = false;
    if (m_effect == EffectId::Off || m_effect == EffectId::ThemeSync || m_effect == EffectId::ThemeSymphony) {
        m_effect = EffectId::Static;
        m_lastOnEffect = EffectId::Static;
    }
    notifyStateUpdated();
}

void Backend::setSecondaryColor(const QString &hex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setSecondaryColor")}, {QStringLiteral("hex"), hex}});
        return;
    }
    bool ok = false;
    const RgbColor parsed = RgbColor::fromHex(hex, m_secondary, &ok);
    if (!ok)
        return;
    m_secondary = parsed;
    if (m_customColors.size() < 2)
        m_customColors = {m_primary, m_secondary};
    else
        m_customColors[1] = m_secondary;
    m_useThemeColors = false;
    emit lightingChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::addColor(const QString &hexOrKey) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("addColor")}, {QStringLiteral("value"), hexOrKey}});
        return;
    }
    if (m_useThemeColors) {
        if (m_themeColorKeys.size() >= kMaxColorStops)
            return;
        const QString key = hexOrKey.trimmed().isEmpty()
                                ? nextUnusedThemeKey(m_themeColorKeys, m_themeRoles)
                                : hexOrKey.trimmed();
        m_themeColorKeys.append(key);
    } else {
        if (m_customColors.size() >= kMaxColorStops)
            return;
        bool ok = false;
        const RgbColor c = hexOrKey.trimmed().isEmpty()
                               ? nextUnusedCustomColor(m_customColors, m_themeRoles)
                               : RgbColor::fromHex(hexOrKey, nextUnusedCustomColor(m_customColors, m_themeRoles), &ok);
        if (!hexOrKey.trimmed().isEmpty() && !ok)
            return;
        m_customColors.append(c);
        if (m_customColors.size() == 2)
            m_secondary = m_customColors[1];
    }
    notifyStateUpdated();
}

void Backend::removeColor(int index) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("removeColor")}, {QStringLiteral("index"), index}});
        return;
    }
    if (m_useThemeColors) {
        if (m_themeColorKeys.size() <= 1 || index < 0 || index >= m_themeColorKeys.size())
            return;
        m_themeColorKeys.removeAt(index);
    } else {
        if (m_customColors.size() <= 1 || index < 0 || index >= m_customColors.size())
            return;
        m_customColors.removeAt(index);
        m_primary = m_customColors[0];
        m_secondary = (m_customColors.size() >= 2) ? m_customColors[1] : m_customColors[0];
    }
    notifyStateUpdated();
}

void Backend::setColorAt(int index, const QString &hexOrKey) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setColorAt")},
                           {QStringLiteral("index"), index},
                           {QStringLiteral("value"), hexOrKey}});
        return;
    }
    if (m_useThemeColors) {
        if (index < 0 || index >= m_themeColorKeys.size() || hexOrKey.trimmed().isEmpty())
            return;
        m_themeColorKeys[index] = hexOrKey.trimmed();
    } else {
        if (index < 0 || index >= m_customColors.size())
            return;
        bool ok = false;
        const RgbColor parsed = RgbColor::fromHex(hexOrKey, m_customColors[index], &ok);
        if (!ok)
            return;
        m_customColors[index] = parsed;
        if (index == 0)
            m_primary = parsed;
        else if (index == 1)
            m_secondary = parsed;
    }
    notifyStateUpdated();
}

void Backend::setBrightness(int percent) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setBrightness")}, {QStringLiteral("value"), percent}});
        return;
    }
    const int clamped = qBound(0, percent, 100);
    if (clamped == m_brightness)
        return;
    m_brightness = clamped;
    emit lightingChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setSpeed(int percent) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setSpeed")}, {QStringLiteral("value"), percent}});
        return;
    }
    const int clamped = qBound(1, percent, 100);
    if (clamped == m_speed)
        return;
    advanceAnimationPhase();
    m_speed = clamped;
    emit lightingChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceSync(const QString &deviceId, bool sync) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceSync")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("sync"), sync}});
        return;
    }
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = sync;

    // Seed custom per-device effect/role from its current Theme Symphony role when first detaching from global sync.
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            if (!sync && !ov.hasEffect) {
                const auto sym = defaultSymphonyForCategory(d.category);
                ov.hasEffect = true;
                ov.effect = sym.effect;
                ov.hasColorSource = true;
                ov.colorSource = ColorSource::Theme;
                ov.hasThemeRole = true;
                ov.themeRole = sym.role;
                ov.hasThemeKeys = true;
                ov.themeColorKeys = sym.themeKeys;
                ov.hasSpeed = true;
                ov.speed = sym.speed;
                d.deviceEffect = sym.effect;
                d.colorSource = ColorSource::Theme;
                d.themeRole = sym.role;
                d.themeColorKeys = sym.themeKeys;
                d.deviceSpeed = sym.speed;
            }
            d.syncWithGlobal = sync;
        }
    }

    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceEnabled(const QString &deviceId, bool enabled) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceEnabled")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("enabled"), enabled}});
        return;
    }
    auto &ov = m_savedOverrides[deviceId];
    ov.hasEnabled = true;
    ov.enabled = enabled;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId)
            d.enabled = enabled;
    }
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceEffect(const QString &deviceId, int effectIndex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceEffect")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("effect"), effectIndex}});
        return;
    }
    const auto eff = static_cast<EffectId>(qBound(0, effectIndex, static_cast<int>(EffectId::Plasma)));
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasEffect = true;
    ov.effect = eff;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.deviceEffect = eff;
        }
    }
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceEffectByName(const QString &deviceId, const QString &name) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceEffect")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("effect"), name}});
        return;
    }
    bool ok = false;
    const EffectId eff = effectIdFromString(name, &ok);
    if (!ok)
        return;
    setDeviceEffect(deviceId, static_cast<int>(eff));
}

void Backend::setDeviceColorSource(const QString &deviceId, const QString &source) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceColorSource")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("source"), source}});
        return;
    }
    bool ok = false;
    const ColorSource src = colorSourceFromString(source, &ok);
    if (!ok)
        return;
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasColorSource = true;
    ov.colorSource = src;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.colorSource = src;
        }
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceThemeRole(const QString &deviceId, const QString &role) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceThemeRole")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("role"), role}});
        return;
    }
    bool ok = false;
    const ThemeRole r = themeRoleFromString(role, &ok);
    if (!ok)
        return;
    QStringList keys;
    switch (r) {
    case ThemeRole::Accent:    keys = {QStringLiteral("accent"), QStringLiteral("secondary")}; break;
    case ThemeRole::Secondary: keys = {QStringLiteral("secondary"), QStringLiteral("accent")}; break;
    case ThemeRole::Tertiary:  keys = {QStringLiteral("tertiary"), QStringLiteral("accent")}; break;
    case ThemeRole::Palette:
        keys = m_themeRoles.orderedKeys.isEmpty()
                   ? QStringList{QStringLiteral("accent"), QStringLiteral("secondary"), QStringLiteral("tertiary")}
                   : m_themeRoles.orderedKeys;
        break;
    }
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasColorSource = true;
    ov.colorSource = ColorSource::Theme;
    ov.hasThemeRole = true;
    ov.themeRole = r;
    ov.hasThemeKeys = true;
    ov.themeColorKeys = keys;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.colorSource = ColorSource::Theme;
            d.themeRole = r;
            d.themeColorKeys = keys;
        }
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceCustomColor(const QString &deviceId, const QString &hex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceCustomColor")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("hex"), hex}});
        return;
    }
    bool ok = false;
    const RgbColor parsed = RgbColor::fromHex(hex, {255, 0, 255}, &ok);
    if (!ok)
        return;
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasColorSource = true;
    ov.colorSource = ColorSource::Custom;
    ov.hasCustomColor = true;
    ov.customColor = parsed;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.colorSource = ColorSource::Custom;
            d.customColor = parsed;
            if (d.customColors.isEmpty())
                d.customColors = {parsed, d.customSecondaryColor};
            else
                d.customColors[0] = parsed;
            ov.hasCustomColors = true;
            ov.customColors = d.customColors;
        }
    }
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceCustomSecondaryColor(const QString &deviceId, const QString &hex) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceCustomSecondaryColor")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("hex"), hex}});
        return;
    }
    bool ok = false;
    const RgbColor parsed = RgbColor::fromHex(hex, {255, 255, 0}, &ok);
    if (!ok)
        return;
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasColorSource = true;
    ov.colorSource = ColorSource::Custom;
    ov.hasCustomSecondary = true;
    ov.customSecondary = parsed;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.colorSource = ColorSource::Custom;
            d.customSecondaryColor = parsed;
            if (d.customColors.size() < 2)
                d.customColors = {d.customColor, parsed};
            else
                d.customColors[1] = parsed;
            ov.hasCustomColors = true;
            ov.customColors = d.customColors;
        }
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::addDeviceColor(const QString &deviceId, const QString &hexOrKey) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("addDeviceColor")},
                           {QStringLiteral("id"), deviceId},
                           {QStringLiteral("value"), hexOrKey}});
        return;
    }
    for (auto &d : m_deviceSnapshots) {
        if (d.id != deviceId)
            continue;
        auto &ov = m_savedOverrides[deviceId];
        if (d.syncWithGlobal) {
            const auto sym = defaultSymphonyForCategory(d.category);
            d.syncWithGlobal = false;
            d.deviceEffect = sym.effect;
            d.colorSource = ColorSource::Theme;
            d.themeColorKeys = sym.themeKeys;
            ov.hasSync = true;
            ov.syncWithGlobal = false;
            ov.hasEffect = true;
            ov.effect = sym.effect;
            ov.hasColorSource = true;
            ov.colorSource = ColorSource::Theme;
        }
        if (d.colorSource == ColorSource::Theme) {
            if (d.themeColorKeys.size() >= kMaxColorStops)
                return;
            const QString key = hexOrKey.trimmed().isEmpty()
                                    ? nextUnusedThemeKey(d.themeColorKeys, m_themeRoles)
                                    : hexOrKey.trimmed();
            d.themeColorKeys.append(key);
            ov.hasThemeKeys = true;
            ov.themeColorKeys = d.themeColorKeys;
        } else {
            if (d.customColors.size() >= kMaxColorStops)
                return;
            bool ok = false;
            const RgbColor c = hexOrKey.trimmed().isEmpty()
                                   ? nextUnusedCustomColor(d.customColors, m_themeRoles)
                                   : RgbColor::fromHex(hexOrKey, nextUnusedCustomColor(d.customColors, m_themeRoles), &ok);
            if (!hexOrKey.trimmed().isEmpty() && !ok)
                return;
            d.customColors.append(c);
            ov.hasCustomColors = true;
            ov.customColors = d.customColors;
        }
        break;
    }
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::removeDeviceColor(const QString &deviceId, int index) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("removeDeviceColor")},
                           {QStringLiteral("id"), deviceId},
                           {QStringLiteral("index"), index}});
        return;
    }
    for (auto &d : m_deviceSnapshots) {
        if (d.id != deviceId)
            continue;
        auto &ov = m_savedOverrides[deviceId];
        if (d.syncWithGlobal) {
            const auto sym = defaultSymphonyForCategory(d.category);
            d.syncWithGlobal = false;
            d.deviceEffect = sym.effect;
            d.colorSource = ColorSource::Theme;
            d.themeColorKeys = sym.themeKeys;
            ov.hasSync = true;
            ov.syncWithGlobal = false;
            ov.hasEffect = true;
            ov.effect = sym.effect;
            ov.hasColorSource = true;
            ov.colorSource = ColorSource::Theme;
        }
        if (d.colorSource == ColorSource::Theme) {
            if (d.themeColorKeys.size() <= 1 || index < 0 || index >= d.themeColorKeys.size())
                return;
            d.themeColorKeys.removeAt(index);
            ov.hasThemeKeys = true;
            ov.themeColorKeys = d.themeColorKeys;
        } else {
            if (d.customColors.size() <= 1 || index < 0 || index >= d.customColors.size())
                return;
            d.customColors.removeAt(index);
            d.customColor = d.customColors[0];
            d.customSecondaryColor = (d.customColors.size() >= 2) ? d.customColors[1] : d.customColors[0];
            ov.hasCustomColors = true;
            ov.customColors = d.customColors;
            ov.hasCustomColor = true;
            ov.customColor = d.customColor;
            ov.hasCustomSecondary = true;
            ov.customSecondary = d.customSecondaryColor;
        }
        break;
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceColorAt(const QString &deviceId, int index, const QString &hexOrKey) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceColorAt")},
                           {QStringLiteral("id"), deviceId},
                           {QStringLiteral("index"), index},
                           {QStringLiteral("value"), hexOrKey}});
        return;
    }
    for (auto &d : m_deviceSnapshots) {
        if (d.id != deviceId)
            continue;
        auto &ov = m_savedOverrides[deviceId];
        if (d.syncWithGlobal) {
            const auto sym = defaultSymphonyForCategory(d.category);
            d.syncWithGlobal = false;
            d.deviceEffect = sym.effect;
            d.colorSource = ColorSource::Theme;
            d.themeColorKeys = sym.themeKeys;
            ov.hasSync = true;
            ov.syncWithGlobal = false;
            ov.hasEffect = true;
            ov.effect = sym.effect;
            ov.hasColorSource = true;
            ov.colorSource = ColorSource::Theme;
        }
        if (d.colorSource == ColorSource::Theme) {
            if (index < 0 || index >= d.themeColorKeys.size() || hexOrKey.trimmed().isEmpty())
                return;
            d.themeColorKeys[index] = hexOrKey.trimmed();
            ov.hasThemeKeys = true;
            ov.themeColorKeys = d.themeColorKeys;
        } else {
            if (index < 0 || index >= d.customColors.size())
                return;
            bool ok = false;
            const RgbColor parsed = RgbColor::fromHex(hexOrKey, d.customColors[index], &ok);
            if (!ok)
                return;
            d.customColors[index] = parsed;
            if (index == 0) {
                d.customColor = parsed;
                ov.hasCustomColor = true;
                ov.customColor = parsed;
            } else if (index == 1) {
                d.customSecondaryColor = parsed;
                ov.hasCustomSecondary = true;
                ov.customSecondary = parsed;
            }
            ov.hasCustomColors = true;
            ov.customColors = d.customColors;
        }
        break;
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::setDeviceSpeed(const QString &deviceId, int speed) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("setDeviceSpeed")}, {QStringLiteral("id"), deviceId}, {QStringLiteral("speed"), speed}});
        return;
    }
    const int clamped = qBound(1, speed, 100);
    advanceAnimationPhase();
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    ov.hasSpeed = true;
    ov.speed = clamped;
    for (auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            d.syncWithGlobal = false;
            d.deviceSpeed = clamped;
        }
    }
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::applyDeviceSettingsToCategory(const QString &deviceId) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("applyDeviceToCategory")}, {QStringLiteral("id"), deviceId}});
        return;
    }
    const RgbDeviceInfo *source = nullptr;
    for (const auto &d : m_deviceSnapshots) {
        if (d.id == deviceId) {
            source = &d;
            break;
        }
    }
    if (!source)
        return;

    const DeviceCategory cat = source->category;
    const bool sync = source->syncWithGlobal;
    const EffectId eff = source->deviceEffect;
    const ColorSource colSrc = source->colorSource;
    const ThemeRole role = source->themeRole;
    const QStringList tKeys = source->themeColorKeys;
    const RgbColor c1 = source->customColor;
    const RgbColor c2 = source->customSecondaryColor;
    const QVector<RgbColor> cList = source->customColors;
    const int spd = source->deviceSpeed;

    for (auto &d : m_deviceSnapshots) {
        if (d.category != cat)
            continue;
        d.syncWithGlobal = sync;
        d.deviceEffect = eff;
        d.colorSource = colSrc;
        d.themeRole = role;
        d.themeColorKeys = tKeys;
        d.customColor = c1;
        d.customSecondaryColor = c2;
        d.customColors = cList;
        d.deviceSpeed = spd;

        auto &ov = m_savedOverrides[d.id];
        ov.hasSync = true;
        ov.syncWithGlobal = sync;
        ov.hasEffect = true;
        ov.effect = eff;
        ov.hasColorSource = true;
        ov.colorSource = colSrc;
        ov.hasThemeRole = true;
        ov.themeRole = role;
        ov.hasThemeKeys = true;
        ov.themeColorKeys = tKeys;
        ov.hasCustomColor = true;
        ov.customColor = c1;
        ov.hasCustomSecondary = true;
        ov.customSecondary = c2;
        ov.hasCustomColors = true;
        ov.customColors = cList;
        ov.hasSpeed = true;
        ov.speed = spd;
    }

    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::resetAllDevicesToSync() {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("resetAllDevicesToSync")}});
        return;
    }
    for (auto &d : m_deviceSnapshots) {
        d.syncWithGlobal = true;
        auto &ov = m_savedOverrides[d.id];
        ov.hasSync = true;
        ov.syncWithGlobal = true;
    }
    emit devicesChanged();
    updateAnimationTimer();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

void Backend::resizeDeviceZone(const QString &deviceId, int zoneIndex, int newCount) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("resizeDeviceZone")},
                           {QStringLiteral("id"), deviceId},
                           {QStringLiteral("zone"), zoneIndex},
                           {QStringLiteral("count"), newCount}});
        return;
    }
    QString zoneId;
    int clamped = newCount;
    for (auto &d : m_deviceSnapshots) {
        if (d.id != deviceId || zoneIndex < 0 || zoneIndex >= d.zones.size())
            continue;
        auto &z = d.zones[zoneIndex];
        if (!z.resizable)
            return;
        clamped = qBound(z.minLeds, newCount, z.maxLeds);
        z.ledCount = clamped;
        zoneId = z.id;
    }
    if (zoneId.isEmpty())
        return;

    m_savedOverrides[deviceId].zoneSizes.insert(zoneId, clamped);
    emit devicesChanged();
    scheduleConfigSave();
    scheduleHardwarePush();
    writeStatusFileNow();
}

bool Backend::saveProfile(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return false;
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("saveProfile")}, {QStringLiteral("name"), trimmed}});
        return true;
    }

    LightingProfile lp;
    lp.name = trimmed;
    lp.effect = m_effect;
    lp.useThemeColors = m_useThemeColors;
    lp.primary = m_primary;
    lp.secondary = m_secondary;
    lp.themeColorKeys = m_themeColorKeys;
    lp.customColors = m_customColors;
    lp.brightness = m_brightness;
    lp.speed = m_speed;

    bool replaced = false;
    for (auto &existing : m_profiles) {
        if (existing.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            existing = lp;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        m_profiles.append(lp);

    emit profilesChanged();
    scheduleConfigSave();
    writeStatusFileNow();
    return true;
}

bool Backend::applyProfile(const QString &name) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("applyProfile")}, {QStringLiteral("name"), name}});
        return true;
    }
    for (const auto &p : m_profiles) {
        if (p.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            m_effect = p.effect;
            if (p.effect != EffectId::Off)
                m_lastOnEffect = p.effect;
            m_useThemeColors = p.useThemeColors;
            m_primary = p.primary;
            m_secondary = p.secondary;
            m_themeColorKeys = p.themeColorKeys.isEmpty()
                                   ? QStringList{QStringLiteral("accent"), QStringLiteral("secondary")}
                                   : p.themeColorKeys;
            m_customColors = p.customColors.isEmpty()
                                 ? QVector<RgbColor>{p.primary, p.secondary}
                                 : p.customColors;
            m_brightness = p.brightness;
            m_speed = p.speed;
            notifyStateUpdated();
            return true;
        }
    }
    return false;
}

bool Backend::deleteProfile(const QString &name) {
    if (m_remoteMode) {
        sendDaemonCommand({{QStringLiteral("cmd"), QStringLiteral("deleteProfile")}, {QStringLiteral("name"), name}});
        return true;
    }
    for (int i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            m_profiles.removeAt(i);
            emit profilesChanged();
            scheduleConfigSave();
            writeStatusFileNow();
            return true;
        }
    }
    return false;
}
