#include "backend.h"

#include "hardware_scanner.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMutexLocker>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVariantMap>

namespace {

constexpr int kAnimFrameMs = 45;     // ~22 FPS: smooth across HID/I2C without saturating SMBus
constexpr int kKeepAliveTickMs = 15000;

QVariantMap deviceInfoToMap(const RgbDeviceInfo &d) {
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
        {QStringLiteral("customColor"), d.customColor.toHex()},
        {QStringLiteral("previewColor"), d.previewColor.toHex()},
        {QStringLiteral("zones"), zoneList},
    };
}

} // namespace

Backend::Backend(Theme *theme,
                 std::unique_ptr<HardwareScanner> scanner,
                 const QString &configDirOverride,
                 bool autoScan,
                 QObject *parent)
    : QObject(parent)
    , m_theme(theme)
    , m_scanner(scanner ? std::move(scanner) : std::make_unique<LinuxHardwareScanner>())
    , m_configDir(configDirOverride.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                      : configDirOverride) {
    m_animClock.start();
    loadConfig();
    syncThemeColors();

    if (m_theme) {
        connect(m_theme, &Theme::changed, this, [this] {
            syncThemeColors();
            emit themePaletteChanged();
            if (m_effect == EffectId::ThemeSync) {
                emit lightingChanged();
                scheduleHardwarePush();
            }
        });
    }

    m_worker = new QObject();
    m_worker->moveToThread(&m_workerThread);
    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_workerThread.start();

    m_animTimer.setInterval(kAnimFrameMs);
    connect(&m_animTimer, &QTimer::timeout, this, [this] {
        scheduleHardwarePush();
    });

    m_keepAliveTimer.setInterval(kKeepAliveTickMs);
    connect(&m_keepAliveTimer, &QTimer::timeout, this, [this] {
        if (m_shuttingDown || m_scanning)
            return;
        QMetaObject::invokeMethod(m_worker, [this] {
            QMutexLocker lock(&m_hwMutex);
            for (auto &dev : m_devices)
                dev->keepAlive();
        }, Qt::QueuedConnection);
    });
    m_keepAliveTimer.start();

    if (autoScan)
        scanHardware();
}

Backend::~Backend() {
    m_shuttingDown = true;
    m_animTimer.stop();
    m_keepAliveTimer.stop();
    m_workerThread.quit();
    m_workerThread.wait(3000);
}

QString Backend::configPath() const {
    return QDir(m_configDir).filePath(QStringLiteral("config.json"));
}

QVariantList Backend::devices() const {
    QVariantList list;
    for (const auto &d : m_deviceSnapshots)
        list.append(deviceInfoToMap(d));
    return list;
}

QVariantList Backend::diagnostics() const {
    QVariantList list;
    for (const auto &diag : m_diagnostics) {
        list.append(QVariantMap{
            {QStringLiteral("severity"), diag.severity},
            {QStringLiteral("source"), diag.source},
            {QStringLiteral("message"), diag.message},
            {QStringLiteral("hint"), diag.hint},
        });
    }
    return list;
}

QVariantList Backend::profiles() const {
    QVariantList list;
    for (const auto &p : m_profiles) {
        list.append(QVariantMap{
            {QStringLiteral("name"), p.name},
            {QStringLiteral("effect"), static_cast<int>(p.effect)},
            {QStringLiteral("effectKey"), effectIdToString(p.effect)},
            {QStringLiteral("primaryColor"), p.primary.toHex()},
            {QStringLiteral("secondaryColor"), p.secondary.toHex()},
            {QStringLiteral("brightness"), p.brightness},
            {QStringLiteral("speed"), p.speed},
        });
    }
    return list;
}

QVariantList Backend::themePaletteSwatches() const {
    QVariantList swatches;
    auto addSwatch = [&](const QString &label, const QColor &c) {
        if (!c.isValid())
            return;
        const QString hex = c.name(QColor::HexRgb).toUpper();
        for (const auto &existing : swatches) {
            if (existing.toMap().value(QStringLiteral("hex")).toString() == hex)
                return;
        }
        swatches.append(QVariantMap{
            {QStringLiteral("label"), label},
            {QStringLiteral("hex"), hex},
        });
    };

    if (m_theme) {
        addSwatch(QStringLiteral("Accent"), m_theme->accent());
        const QVariantMap colors = m_theme->colors();
        static const QPair<const char *, const char *> kKeys[] = {
            {"magenta", "Magenta"},
            {"cyan", "Cyan"},
            {"blue", "Blue"},
            {"green", "Green"},
            {"yellow", "Yellow"},
            {"red", "Red"},
        };
        for (const auto &pair : kKeys) {
            const QColor c(colors.value(QString::fromLatin1(pair.first)).toString());
            addSwatch(QString::fromLatin1(pair.second), c);
        }
    }

    // Ensure rich fallback swatches even outside an Omarchy theme.
    addSwatch(QStringLiteral("Amber"), QColor("#FFD60A"));
    addSwatch(QStringLiteral("Magenta"), QColor("#FF00FF"));
    addSwatch(QStringLiteral("Cyan"), QColor("#00E5FF"));
    addSwatch(QStringLiteral("White"), QColor("#FFFFFF"));
    return swatches;
}

int Backend::deviceCount() const {
    return m_deviceSnapshots.size();
}

int Backend::totalLeds() const {
    int sum = 0;
    for (const auto &d : m_deviceSnapshots)
        sum += d.totalLeds();
    return sum;
}

void Backend::setSelectedDeviceIndex(int index) {
    const int clamped = qBound(0, index, m_deviceSnapshots.size());
    if (m_selectedDeviceIndex == clamped)
        return;
    m_selectedDeviceIndex = clamped;
    emit selectedDeviceIndexChanged();
}

void Backend::syncThemeColors() {
    if (!m_theme)
        return;
    m_themeAccent = RgbColor::fromQColor(m_theme->accent());
    const QVariantMap colors = m_theme->colors();
    QColor sec(colors.value(QStringLiteral("cyan")).toString());
    if (!sec.isValid())
        sec = QColor(colors.value(QStringLiteral("blue")).toString());
    if (!sec.isValid())
        sec = m_theme->foreground();
    m_themeSecondary = RgbColor::fromQColor(sec);
}

EffectParams Backend::currentEffectParams() const {
    EffectParams params;
    params.effect = m_effect;
    params.primary = m_primary;
    params.secondary = m_secondary;
    params.themeAccent = m_themeAccent;
    params.themeSecondary = m_themeSecondary;
    params.brightness = m_brightness;
    params.speed = m_speed;
    return params;
}

void Backend::loadConfig() {
    m_profiles = {
        {QStringLiteral("Omarchy Theme"), EffectId::ThemeSync, m_themeAccent, m_themeSecondary, 100, 50},
        {QStringLiteral("Lights Off"), EffectId::Off, {0, 0, 0}, {0, 0, 0}, 100, 50},
        {QStringLiteral("Synthwave"), EffectId::Runway, {255, 0, 255}, {255, 255, 0}, 100, 45},
    };

    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return;

    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();

    bool okEffect = false;
    const EffectId loadedEffect = effectIdFromString(root.value(QStringLiteral("effect")).toString(), &okEffect);
    if (okEffect)
        m_effect = loadedEffect;
    bool okLast = false;
    const EffectId loadedLast = effectIdFromString(root.value(QStringLiteral("lastOnEffect")).toString(), &okLast);
    if (okLast && loadedLast != EffectId::Off)
        m_lastOnEffect = loadedLast;

    if (root.contains(QStringLiteral("primaryColor")))
        m_primary = RgbColor::fromHex(root.value(QStringLiteral("primaryColor")).toString(), m_primary);
    if (root.contains(QStringLiteral("secondaryColor")))
        m_secondary = RgbColor::fromHex(root.value(QStringLiteral("secondaryColor")).toString(), m_secondary);
    if (root.contains(QStringLiteral("brightness")))
        m_brightness = qBound(0, root.value(QStringLiteral("brightness")).toInt(100), 100);
    if (root.contains(QStringLiteral("speed")))
        m_speed = qBound(1, root.value(QStringLiteral("speed")).toInt(50), 100);

    const QJsonObject devOverrides = root.value(QStringLiteral("devices")).toObject();
    for (auto it = devOverrides.begin(); it != devOverrides.end(); ++it) {
        const QJsonObject obj = it.value().toObject();
        SavedDeviceOverride ov;
        if (obj.contains(QStringLiteral("enabled"))) {
            ov.hasEnabled = true;
            ov.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
        }
        if (obj.contains(QStringLiteral("syncWithGlobal"))) {
            ov.hasSync = true;
            ov.syncWithGlobal = obj.value(QStringLiteral("syncWithGlobal")).toBool(true);
        }
        if (obj.contains(QStringLiteral("customColor"))) {
            ov.hasCustomColor = true;
            ov.customColor = RgbColor::fromHex(obj.value(QStringLiteral("customColor")).toString(), ov.customColor);
        }
        const QJsonObject zObj = obj.value(QStringLiteral("zones")).toObject();
        for (auto zit = zObj.begin(); zit != zObj.end(); ++zit)
            ov.zoneSizes.insert(zit.key(), zit.value().toInt());
        m_savedOverrides.insert(it.key(), ov);
    }

    if (root.contains(QStringLiteral("profiles")) && root.value(QStringLiteral("profiles")).isArray()) {
        QVector<LightingProfile> loadedProfiles;
        const QJsonArray arr = root.value(QStringLiteral("profiles")).toArray();
        for (const auto &val : arr) {
            const QJsonObject pObj = val.toObject();
            const QString name = pObj.value(QStringLiteral("name")).toString().trimmed();
            if (name.isEmpty())
                continue;
            LightingProfile lp;
            lp.name = name;
            lp.effect = effectIdFromString(pObj.value(QStringLiteral("effect")).toString());
            lp.primary = RgbColor::fromHex(pObj.value(QStringLiteral("primaryColor")).toString(), {255, 0, 255});
            lp.secondary = RgbColor::fromHex(pObj.value(QStringLiteral("secondaryColor")).toString(), {255, 255, 0});
            lp.brightness = qBound(0, pObj.value(QStringLiteral("brightness")).toInt(100), 100);
            lp.speed = qBound(1, pObj.value(QStringLiteral("speed")).toInt(50), 100);
            loadedProfiles.append(lp);
        }
        if (!loadedProfiles.isEmpty())
            m_profiles = loadedProfiles;
    }
}

void Backend::saveConfig() const {
    QDir().mkpath(m_configDir);

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("effect"), effectIdToString(m_effect));
    root.insert(QStringLiteral("lastOnEffect"), effectIdToString(m_lastOnEffect));
    root.insert(QStringLiteral("primaryColor"), m_primary.toHex());
    root.insert(QStringLiteral("secondaryColor"), m_secondary.toHex());
    root.insert(QStringLiteral("brightness"), m_brightness);
    root.insert(QStringLiteral("speed"), m_speed);

    QJsonObject devObj;
    for (auto it = m_savedOverrides.begin(); it != m_savedOverrides.end(); ++it) {
        QJsonObject o;
        if (it.value().hasEnabled)
            o.insert(QStringLiteral("enabled"), it.value().enabled);
        if (it.value().hasSync)
            o.insert(QStringLiteral("syncWithGlobal"), it.value().syncWithGlobal);
        if (it.value().hasCustomColor)
            o.insert(QStringLiteral("customColor"), it.value().customColor.toHex());
        if (!it.value().zoneSizes.isEmpty()) {
            QJsonObject z;
            for (auto zit = it.value().zoneSizes.begin(); zit != it.value().zoneSizes.end(); ++zit)
                z.insert(zit.key(), zit.value());
            o.insert(QStringLiteral("zones"), z);
        }
        devObj.insert(it.key(), o);
    }
    root.insert(QStringLiteral("devices"), devObj);

    QJsonArray profArr;
    for (const auto &p : m_profiles) {
        profArr.append(QJsonObject{
            {QStringLiteral("name"), p.name},
            {QStringLiteral("effect"), effectIdToString(p.effect)},
            {QStringLiteral("primaryColor"), p.primary.toHex()},
            {QStringLiteral("secondaryColor"), p.secondary.toHex()},
            {QStringLiteral("brightness"), p.brightness},
            {QStringLiteral("speed"), p.speed},
        });
    }
    root.insert(QStringLiteral("profiles"), profArr);

    // Atomic save: refuse direct-write fallback so config is never truncated in place.
    QSaveFile out(configPath());
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly))
        return;
    out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    out.commit();
}

void Backend::applySavedOverridesLocked() {
    for (auto &dev : m_devices) {
        auto &info = dev->info();
        const auto it = m_savedOverrides.constFind(info.id);
        if (it == m_savedOverrides.constEnd())
            continue;
        if (it->hasEnabled)
            info.enabled = it->enabled;
        if (it->hasSync)
            info.syncWithGlobal = it->syncWithGlobal;
        if (it->hasCustomColor)
            info.customColor = it->customColor;
        for (int z = 0; z < info.zones.size(); ++z) {
            const auto zit = it->zoneSizes.constFind(info.zones[z].id);
            if (zit != it->zoneSizes.constEnd() && info.zones[z].resizable) {
                dev->resizeZone(z, zit.value());
            }
        }
    }
}

void Backend::applyFrameNowLocked(double timeSec) {
    const EffectParams params = currentEffectParams();

    for (auto &dev : m_devices) {
        auto &info = dev->info();
        const int ledCount = info.totalLeds();
        if (ledCount <= 0)
            continue;

        QVector<RgbColor> frame;
        if (!info.enabled || params.effect == EffectId::Off) {
            frame.fill({0, 0, 0}, ledCount);
        } else if (!info.syncWithGlobal) {
            frame.fill(info.customColor.scaled(params.brightness), ledCount);
        } else {
            frame = renderEffectFrame(ledCount, timeSec, params);
        }

        dev->applyColors(frame);
        info.previewColor = frame.isEmpty() ? RgbColor{0, 0, 0} : frame.first();
    }
}

void Backend::scanHardwareSync(bool applyImmediately) {
    QElapsedTimer timer;
    timer.start();

    auto scanRes = m_scanner->scan();
    const int elapsed = static_cast<int>(timer.elapsed());

    QVector<RgbDeviceInfo> snapshots;
    {
        QMutexLocker lock(&m_hwMutex);
        m_devices = std::move(scanRes.devices);
        applySavedOverridesLocked();
        if (applyImmediately)
            applyFrameNowLocked(m_animClock.elapsed() / 1000.0);
        snapshots.reserve(static_cast<int>(m_devices.size()));
        for (const auto &dev : m_devices)
            snapshots.append(dev->info());
    }

    m_deviceSnapshots = std::move(snapshots);
    m_diagnostics = std::move(scanRes.diagnostics);
    m_scanTimeMs = elapsed;
    m_scanning = false;
    if (m_selectedDeviceIndex > m_deviceSnapshots.size())
        m_selectedDeviceIndex = 0;

    setStatus(tr("%Ln devices ready", "", m_deviceSnapshots.size()));
    emit scanningChanged();
    emit devicesChanged();
    emit diagnosticsChanged();
    emit selectedDeviceIndexChanged();
    updateAnimationTimer();
}

void Backend::flushHardwareSync() {
    QVector<RgbDeviceInfo> snapshots;
    {
        QMutexLocker lock(&m_hwMutex);
        applyFrameNowLocked(m_animClock.elapsed() / 1000.0);
        snapshots.reserve(static_cast<int>(m_devices.size()));
        for (const auto &dev : m_devices)
            snapshots.append(dev->info());
    }
    m_deviceSnapshots = std::move(snapshots);
    emit devicesChanged();
}

void Backend::scanHardware() {
    if (m_scanning || m_shuttingDown)
        return;
    m_scanning = true;
    setStatus(tr("Scanning hardware..."));
    emit scanningChanged();

    auto locker = std::make_shared<QEventLoopLocker>();
    QMetaObject::invokeMethod(m_worker, [this, locker] {
        QElapsedTimer timer;
        timer.start();
        auto scanRes = m_scanner->scan();
        const int elapsed = static_cast<int>(timer.elapsed());

        QVector<RgbDeviceInfo> snapshots;
        {
            QMutexLocker lock(&m_hwMutex);
            m_devices = std::move(scanRes.devices);
            applySavedOverridesLocked();
            applyFrameNowLocked(m_animClock.elapsed() / 1000.0);
            snapshots.reserve(static_cast<int>(m_devices.size()));
            for (const auto &dev : m_devices)
                snapshots.append(dev->info());
        }

        auto diagnostics = std::move(scanRes.diagnostics);
        QMetaObject::invokeMethod(this, [this, snapshots = std::move(snapshots), diagnostics = std::move(diagnostics), elapsed, locker]() mutable {
            m_deviceSnapshots = std::move(snapshots);
            m_diagnostics = std::move(diagnostics);
            m_scanTimeMs = elapsed;
            m_scanning = false;
            if (m_selectedDeviceIndex > m_deviceSnapshots.size()) {
                m_selectedDeviceIndex = 0;
                emit selectedDeviceIndexChanged();
            }
            setStatus(tr("%Ln devices ready", "", m_deviceSnapshots.size()));
            emit scanningChanged();
            emit devicesChanged();
            emit diagnosticsChanged();
            updateAnimationTimer();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::scheduleHardwarePush() {
    if (m_shuttingDown || m_scanning || m_pushQueued)
        return;
    m_pushQueued = true;

    auto locker = std::make_shared<QEventLoopLocker>();
    QMetaObject::invokeMethod(m_worker, [this, locker] {
        QVector<RgbDeviceInfo> snapshots;
        {
            QMutexLocker lock(&m_hwMutex);
            applyFrameNowLocked(m_animClock.elapsed() / 1000.0);
            snapshots.reserve(static_cast<int>(m_devices.size()));
            for (const auto &dev : m_devices)
                snapshots.append(dev->info());
        }

        QMetaObject::invokeMethod(this, [this, snapshots = std::move(snapshots), locker]() mutable {
            m_pushQueued = false;
            m_deviceSnapshots = std::move(snapshots);
            emit devicesChanged();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::updateAnimationTimer() {
    if (effectIsAnimated(m_effect) && !m_deviceSnapshots.isEmpty()) {
        if (!m_animTimer.isActive())
            m_animTimer.start();
    } else {
        m_animTimer.stop();
    }
}

void Backend::setStatus(const QString &msg) {
    if (m_statusText == msg)
        return;
    m_statusText = msg;
    emit statusTextChanged();
}

void Backend::toggleLights() {
    if (m_effect == EffectId::Off) {
        setEffect(static_cast<int>(m_lastOnEffect == EffectId::Off ? EffectId::ThemeSync : m_lastOnEffect));
    } else {
        lightsOff();
    }
}

void Backend::lightsOff() {
    if (m_effect != EffectId::Off)
        m_lastOnEffect = m_effect;
    m_effect = EffectId::Off;
    saveConfig();
    emit lightingChanged();
    updateAnimationTimer();
    scheduleHardwarePush();
}

void Backend::enableThemeSync() {
    setEffect(static_cast<int>(EffectId::ThemeSync));
}

void Backend::setEffect(int effectIndex) {
    const int clamped = qBound(0, effectIndex, static_cast<int>(EffectId::Runway));
    const auto next = static_cast<EffectId>(clamped);
    if (next != EffectId::Off)
        m_lastOnEffect = next;
    m_effect = next;
    saveConfig();
    emit lightingChanged();
    updateAnimationTimer();
    scheduleHardwarePush();
}

void Backend::setEffectByName(const QString &name) {
    bool ok = false;
    const EffectId id = effectIdFromString(name, &ok);
    if (ok)
        setEffect(static_cast<int>(id));
}

void Backend::setPrimaryColor(const QString &hex) {
    const RgbColor next = RgbColor::fromHex(hex, m_primary);
    m_primary = next;
    if (m_effect == EffectId::Off || m_effect == EffectId::ThemeSync) {
        m_effect = EffectId::Static;
        m_lastOnEffect = m_effect;
    }
    saveConfig();
    emit lightingChanged();
    updateAnimationTimer();
    scheduleHardwarePush();
}

void Backend::setSecondaryColor(const QString &hex) {
    m_secondary = RgbColor::fromHex(hex, m_secondary);
    saveConfig();
    emit lightingChanged();
    scheduleHardwarePush();
}

void Backend::setBrightness(int percent) {
    const int clamped = qBound(0, percent, 100);
    if (m_brightness == clamped)
        return;
    m_brightness = clamped;
    saveConfig();
    emit lightingChanged();
    scheduleHardwarePush();
}

void Backend::setSpeed(int percent) {
    const int clamped = qBound(1, percent, 100);
    if (m_speed == clamped)
        return;
    m_speed = clamped;
    saveConfig();
    emit lightingChanged();
}

void Backend::setDeviceSync(const QString &deviceId, bool sync) {
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = sync;
    {
        QMutexLocker lock(&m_hwMutex);
        for (auto &dev : m_devices) {
            if (dev->info().id == deviceId)
                dev->info().syncWithGlobal = sync;
        }
    }
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId)
            snap.syncWithGlobal = sync;
    }
    saveConfig();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::setDeviceEnabled(const QString &deviceId, bool enabled) {
    auto &ov = m_savedOverrides[deviceId];
    ov.hasEnabled = true;
    ov.enabled = enabled;
    {
        QMutexLocker lock(&m_hwMutex);
        for (auto &dev : m_devices) {
            if (dev->info().id == deviceId)
                dev->info().enabled = enabled;
        }
    }
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId)
            snap.enabled = enabled;
    }
    saveConfig();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::setDeviceCustomColor(const QString &deviceId, const QString &hex) {
    const RgbColor color = RgbColor::fromHex(hex);
    auto &ov = m_savedOverrides[deviceId];
    ov.hasCustomColor = true;
    ov.customColor = color;
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    {
        QMutexLocker lock(&m_hwMutex);
        for (auto &dev : m_devices) {
            if (dev->info().id == deviceId) {
                dev->info().customColor = color;
                dev->info().syncWithGlobal = false;
            }
        }
    }
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId) {
            snap.customColor = color;
            snap.syncWithGlobal = false;
        }
    }
    saveConfig();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::resizeDeviceZone(const QString &deviceId, int zoneIndex, int newCount) {
    QString zoneId;
    int clamped = newCount;
    {
        QMutexLocker lock(&m_hwMutex);
        for (auto &dev : m_devices) {
            if (dev->info().id != deviceId)
                continue;
            if (!dev->resizeZone(zoneIndex, newCount))
                return;
            zoneId = dev->info().zones[zoneIndex].id;
            clamped = dev->info().zones[zoneIndex].ledCount;
        }
    }
    if (zoneId.isEmpty())
        return;

    m_savedOverrides[deviceId].zoneSizes.insert(zoneId, clamped);
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId && zoneIndex >= 0 && zoneIndex < snap.zones.size())
            snap.zones[zoneIndex].ledCount = clamped;
    }
    saveConfig();
    emit devicesChanged();
    scheduleHardwarePush();
}

bool Backend::saveProfile(const QString &name) {
    const QString clean = name.trimmed();
    if (clean.isEmpty())
        return false;

    LightingProfile lp;
    lp.name = clean;
    lp.effect = m_effect;
    lp.primary = m_primary;
    lp.secondary = m_secondary;
    lp.brightness = m_brightness;
    lp.speed = m_speed;

    bool replaced = false;
    for (auto &existing : m_profiles) {
        if (existing.name.compare(clean, Qt::CaseInsensitive) == 0) {
            existing = lp;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        m_profiles.append(lp);

    saveConfig();
    emit profilesChanged();
    return true;
}

bool Backend::applyProfile(const QString &name) {
    const QString clean = name.trimmed();
    for (const auto &p : m_profiles) {
        if (p.name.compare(clean, Qt::CaseInsensitive) != 0)
            continue;
        m_effect = p.effect;
        if (p.effect != EffectId::Off)
            m_lastOnEffect = p.effect;
        m_primary = p.primary;
        m_secondary = p.secondary;
        m_brightness = p.brightness;
        m_speed = p.speed;
        saveConfig();
        emit lightingChanged();
        updateAnimationTimer();
        scheduleHardwarePush();
        return true;
    }
    return false;
}

bool Backend::deleteProfile(const QString &name) {
    const QString clean = name.trimmed();
    for (int i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].name.compare(clean, Qt::CaseInsensitive) == 0) {
            m_profiles.removeAt(i);
            saveConfig();
            emit profilesChanged();
            return true;
        }
    }
    return false;
}
