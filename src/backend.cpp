#include "backend.h"

#include "hardware_scanner.h"
#include "theme.h"

#include <QDir>
#include <QFile>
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
                 QObject *parent)
    : QObject(parent)
    , m_theme(theme)
    , m_scanner(scanner ? std::move(scanner) : std::make_unique<LinuxHardwareScanner>())
    , m_configDir(configDirOverride.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                      : configDirOverride)
    , m_headlessMode(headlessMode)
    , m_dryRun(dryRun) {
    m_phaseClock.start();
    // Sync theme palette BEFORE loadConfig so built-in default profiles inherit live theme colors.
    syncThemeColors();
    loadConfig();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDebounceMs);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { saveConfig(); });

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
    }

    if (autoScan)
        scanHardware();
}

Backend::~Backend() {
    m_shuttingDown.store(true);
    m_animTimer.stop();
    m_keepAliveTimer.stop();
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        saveConfig();
    }
    if (m_workerThread.isRunning()) {
        m_workerThread.quit();
        // Wait until the worker exits cleanly so m_hwMutex and m_devices are never destroyed under it.
        m_workerThread.wait();
    }
}

QString Backend::configPath() const {
    return QDir(m_configDir).filePath(QStringLiteral("config.json"));
}

void Backend::setStaticThemeColors(const RgbColor &accent, const RgbColor &secondary) {
    m_themeAccent = accent;
    m_themeSecondary = secondary;
    emit themePaletteChanged();
}

QString Backend::findDeviceId(const QString &query) const {
    const QString q = query.trimmed();
    if (q.isEmpty())
        return {};
    for (const auto &d : m_deviceSnapshots) {
        if (d.id.compare(q, Qt::CaseInsensitive) == 0)
            return d.id;
    }
    for (const auto &d : m_deviceSnapshots) {
        if (d.name.contains(q, Qt::CaseInsensitive))
            return d.id;
    }
    return {};
}

QVariantList Backend::devices() const {
    QVariantList list;
    for (const auto &d : m_deviceSnapshots)
        list.append(deviceInfoToMap(d));
    return list;
}

QVariantList Backend::diagnostics() const {
    QVariantList list;
    auto appendList = [&](const QVector<HardwareDiagnostic> &src) {
        for (const auto &diag : src) {
            list.append(QVariantMap{
                {QStringLiteral("severity"), diag.severity},
                {QStringLiteral("source"), diag.source},
                {QStringLiteral("message"), diag.message},
                {QStringLiteral("hint"), diag.hint},
            });
        }
    };
    appendList(m_configDiagnostics);
    appendList(m_diagnostics);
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

void Backend::advanceAnimationPhase() {
    const double dtSec = m_phaseClock.restart() / 1000.0;
    if (dtSec > 0.0 && dtSec < 1.0)
        m_animPhase += dtSec * effectSpeedRate(m_speed);
}

void Backend::loadConfig() {
    m_profiles = {
        {QStringLiteral("Omarchy Theme"), EffectId::ThemeSync, m_themeAccent, m_themeSecondary, 100, 50},
        {QStringLiteral("Lights Off"), EffectId::Off, {0, 0, 0}, {0, 0, 0}, 100, 50},
        {QStringLiteral("Synthwave"), EffectId::Runway, {255, 0, 255}, {255, 255, 0}, 100, 45},
    };

    QFile f(configPath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return;

    QJsonParseError err {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        m_configDiagnostics.append({
            QStringLiteral("warning"),
            QStringLiteral("Configuration"),
            QStringLiteral("Could not parse %1 (%2); loaded defaults.").arg(configPath(), err.errorString()),
            QStringLiteral("Saving a setting will rewrite a clean configuration file."),
        });
        return;
    }

    const QJsonObject root = doc.object();

    bool okEffect = false;
    const EffectId loadedEffect = effectIdFromString(root.value(QStringLiteral("effect")).toString(), &okEffect);
    if (okEffect) {
        m_effect = loadedEffect;
        if (m_effect != EffectId::Off)
            m_lastOnEffect = m_effect;
    }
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

    // Respect an explicitly saved profiles array even when empty so deleted profiles stay deleted.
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
        m_profiles = loadedProfiles;
    }
}

void Backend::saveConfig() const {
    if (m_dryRun)
        return;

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

void Backend::scheduleConfigSave() {
    if (m_dryRun)
        return;
    if (m_headlessMode) {
        saveConfig();
        return;
    }
    m_saveTimer.start();
}

void Backend::saveConfigNow() {
    if (m_saveTimer.isActive())
        m_saveTimer.stop();
    saveConfig();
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

Backend::FrameReport Backend::applyFrameNowLocked(const EffectParams &params,
                                                  const QMap<QString, SavedDeviceOverride> &overrides,
                                                  double phaseCycles) {
    FrameReport report;
    applySavedOverridesLocked(overrides);

    for (auto &dev : m_devices) {
        if (m_shuttingDown.load())
            break;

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
            frame = renderEffectPhase(ledCount, phaseCycles, params);
        }

        info.lastError.clear();
        const bool ok = m_dryRun ? true : dev->applyColors(frame);
        info.writeOk = ok;
        if (ok) {
            info.lastError.clear();
            info.previewColor = frame.isEmpty() ? RgbColor{0, 0, 0} : frame.first();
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
    const auto overridesCopy = m_savedOverrides;

    QVector<RgbDeviceInfo> snapshots;
    FrameReport report;
    {
        QMutexLocker lock(&m_hwMutex);
        m_devices = std::move(scanRes.devices);
        applySavedOverridesLocked(overridesCopy);
        if (applyImmediately) {
            report = applyFrameNowLocked(params, overridesCopy, m_animPhase);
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
}

bool Backend::flushHardwareSync() {
    const EffectParams params = currentEffectParams();
    const auto overridesCopy = m_savedOverrides;
    FrameReport report;
    {
        QMutexLocker lock(&m_hwMutex);
        report = applyFrameNowLocked(params, overridesCopy, m_animPhase);
        for (int i = 0; i < static_cast<int>(m_devices.size()) && i < m_deviceSnapshots.size(); ++i) {
            m_deviceSnapshots[i].previewColor = m_devices[static_cast<size_t>(i)]->info().previewColor;
            m_deviceSnapshots[i].writeOk = m_devices[static_cast<size_t>(i)]->info().writeOk;
            m_deviceSnapshots[i].lastError = m_devices[static_cast<size_t>(i)]->info().lastError;
        }
    }
    m_previewColors = std::move(report.previewColors);
    m_deviceErrors = std::move(report.deviceErrors);
    emit previewColorsChanged();
    return report.allSucceeded;
}

void Backend::scanHardware() {
    if (m_headlessMode) {
        scanHardwareSync(true);
        return;
    }
    if (m_scanning || m_shuttingDown.load())
        return;
    m_scanning = true;
    emit scanningChanged();

    const EffectParams params = currentEffectParams();
    const auto overridesCopy = m_savedOverrides;
    const double phase = m_animPhase;
    auto locker = std::make_shared<QEventLoopLocker>();

    QMetaObject::invokeMethod(m_worker, [this, params, overridesCopy, phase, locker] {
        QElapsedTimer timer;
        timer.start();
        auto scanRes = m_scanner->scan();
        const int elapsed = static_cast<int>(timer.elapsed());

        QVector<RgbDeviceInfo> snapshots;
        FrameReport report;
        {
            QMutexLocker lock(&m_hwMutex);
            m_devices = std::move(scanRes.devices);
            report = applyFrameNowLocked(params, overridesCopy, phase);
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
            if (m_selectedDeviceIndex > m_deviceSnapshots.size()) {
                m_selectedDeviceIndex = 0;
                emit selectedDeviceIndexChanged();
            }
            emit scanningChanged();
            emit devicesChanged();
            emit previewColorsChanged();
            emit diagnosticsChanged();
            updateAnimationTimer();

            // Re-push immediately if the user changed state while the scan was running.
            if (m_pushDirty && !m_shuttingDown.load()) {
                m_pushDirty = false;
                scheduleHardwarePush();
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::scheduleHardwarePush() {
    if (m_shuttingDown.load() || m_headlessMode)
        return;
    if (m_scanning || m_pushQueued) {
        // Coalesce without losing the latest state transition (e.g. Lights Off during an animation frame).
        m_pushDirty = true;
        return;
    }
    m_pushQueued = true;
    m_pushDirty = false;

    const EffectParams params = currentEffectParams();
    const auto overridesCopy = m_savedOverrides;
    const double phase = m_animPhase;
    auto locker = std::make_shared<QEventLoopLocker>();

    QMetaObject::invokeMethod(m_worker, [this, params, overridesCopy, phase, locker] {
        FrameReport report;
        {
            QMutexLocker lock(&m_hwMutex);
            report = applyFrameNowLocked(params, overridesCopy, phase);
        }

        QMetaObject::invokeMethod(this, [this, report = std::move(report), locker]() mutable {
            m_pushQueued = false;
            m_previewColors = std::move(report.previewColors);
            m_deviceErrors = std::move(report.deviceErrors);
            // Emit only previewColorsChanged() so QML ListView delegates & zone SpinBoxes are never rebuilt at 22 FPS.
            emit previewColorsChanged();

            if (m_pushDirty && !m_shuttingDown.load()) {
                m_pushDirty = false;
                scheduleHardwarePush();
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Backend::updateAnimationTimer() {
    if (m_headlessMode)
        return;
    if (effectIsAnimated(m_effect) && !m_deviceSnapshots.isEmpty()) {
        if (!m_animTimer.isActive()) {
            m_phaseClock.restart();
            m_animTimer.start();
        }
    } else {
        m_animTimer.stop();
    }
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
    scheduleConfigSave();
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
    scheduleConfigSave();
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
    bool ok = false;
    const RgbColor next = RgbColor::fromHex(hex, m_primary, &ok);
    if (!ok)
        return;
    m_primary = next;
    if (m_effect == EffectId::Off || m_effect == EffectId::ThemeSync) {
        m_effect = EffectId::Static;
        m_lastOnEffect = m_effect;
    }
    scheduleConfigSave();
    emit lightingChanged();
    updateAnimationTimer();
    scheduleHardwarePush();
}

void Backend::setSecondaryColor(const QString &hex) {
    bool ok = false;
    const RgbColor next = RgbColor::fromHex(hex, m_secondary, &ok);
    if (!ok)
        return;
    m_secondary = next;
    scheduleConfigSave();
    emit lightingChanged();
    scheduleHardwarePush();
}

void Backend::setBrightness(int percent) {
    const int clamped = qBound(0, percent, 100);
    if (m_brightness == clamped)
        return;
    m_brightness = clamped;
    scheduleConfigSave();
    emit lightingChanged();
    scheduleHardwarePush();
}

void Backend::setSpeed(int percent) {
    const int clamped = qBound(1, percent, 100);
    if (m_speed == clamped)
        return;
    // Integrate elapsed time at the previous speed before switching so animation phase never jumps.
    advanceAnimationPhase();
    m_speed = clamped;
    scheduleConfigSave();
    emit lightingChanged();
}

void Backend::setDeviceSync(const QString &deviceId, bool sync) {
    auto &ov = m_savedOverrides[deviceId];
    ov.hasSync = true;
    ov.syncWithGlobal = sync;
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId)
            snap.syncWithGlobal = sync;
    }
    scheduleConfigSave();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::setDeviceEnabled(const QString &deviceId, bool enabled) {
    auto &ov = m_savedOverrides[deviceId];
    ov.hasEnabled = true;
    ov.enabled = enabled;
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId)
            snap.enabled = enabled;
    }
    scheduleConfigSave();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::setDeviceCustomColor(const QString &deviceId, const QString &hex) {
    RgbColor fallback{255, 0, 255};
    for (const auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId) {
            fallback = snap.customColor;
            break;
        }
    }
    bool ok = false;
    const RgbColor color = RgbColor::fromHex(hex, fallback, &ok);
    if (!ok)
        return;

    auto &ov = m_savedOverrides[deviceId];
    ov.hasCustomColor = true;
    ov.customColor = color;
    ov.hasSync = true;
    ov.syncWithGlobal = false;
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id == deviceId) {
            snap.customColor = color;
            snap.syncWithGlobal = false;
        }
    }
    scheduleConfigSave();
    emit devicesChanged();
    scheduleHardwarePush();
}

void Backend::resizeDeviceZone(const QString &deviceId, int zoneIndex, int newCount) {
    QString zoneId;
    int clamped = newCount;
    for (auto &snap : m_deviceSnapshots) {
        if (snap.id != deviceId)
            continue;
        if (zoneIndex < 0 || zoneIndex >= snap.zones.size() || !snap.zones[zoneIndex].resizable)
            return;
        clamped = qBound(snap.zones[zoneIndex].minLeds, newCount, snap.zones[zoneIndex].maxLeds);
        snap.zones[zoneIndex].ledCount = clamped;
        zoneId = snap.zones[zoneIndex].id;
        break;
    }
    if (zoneId.isEmpty())
        return;

    m_savedOverrides[deviceId].zoneSizes.insert(zoneId, clamped);
    scheduleConfigSave();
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

    scheduleConfigSave();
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
        scheduleConfigSave();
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
            scheduleConfigSave();
            emit profilesChanged();
            return true;
        }
    }
    return false;
}
