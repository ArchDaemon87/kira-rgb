#pragma once

#include "effects_engine.h"
#include "rgb_driver.h"
#include "rgb_types.h"

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QJsonObject>
#include <QLocalSocket>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <vector>

class Theme;

struct LightingProfile {
    QString name;
    EffectId effect = EffectId::Static;
    bool useThemeColors = true;
    RgbColor primary{255, 0, 255};
    RgbColor secondary{255, 255, 0};
    QStringList themeColorKeys = {QStringLiteral("accent"), QStringLiteral("secondary")};
    QVector<RgbColor> customColors = {{255, 0, 255}, {255, 255, 0}};
    int brightness = 100;
    int speed = 50;
};

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantMap previewColors READ previewColors NOTIFY previewColorsChanged)
    Q_PROPERTY(QVariantMap deviceErrors READ deviceErrors NOTIFY previewColorsChanged)
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY diagnosticsChanged)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList themePaletteSwatches READ themePaletteSwatches NOTIFY themePaletteChanged)
    Q_PROPERTY(QVariantList activeColors READ activeColors NOTIFY lightingChanged)
    Q_PROPERTY(QVariantList availableThemeColors READ availableThemeColors NOTIFY themePaletteChanged)

    Q_PROPERTY(int deviceCount READ deviceCount NOTIFY devicesChanged)
    Q_PROPERTY(int totalLeds READ totalLeds NOTIFY devicesChanged)
    Q_PROPERTY(int selectedDeviceIndex READ selectedDeviceIndex WRITE setSelectedDeviceIndex NOTIFY selectedDeviceIndexChanged)

    Q_PROPERTY(int activeEffect READ activeEffect NOTIFY lightingChanged)
    Q_PROPERTY(QString activeEffectKey READ activeEffectKey NOTIFY lightingChanged)
    Q_PROPERTY(bool lightsOn READ lightsOn NOTIFY lightingChanged)
    Q_PROPERTY(bool themeSync READ themeSync NOTIFY lightingChanged)
    Q_PROPERTY(bool themeSymphony READ themeSymphony NOTIFY lightingChanged)
    Q_PROPERTY(bool useThemeColors READ useThemeColors NOTIFY lightingChanged)
    Q_PROPERTY(QString primaryColor READ primaryColor NOTIFY lightingChanged)
    Q_PROPERTY(QString secondaryColor READ secondaryColor NOTIFY lightingChanged)
    Q_PROPERTY(QString themeAccentColor READ themeAccentColor NOTIFY themePaletteChanged)
    Q_PROPERTY(QString themeSecondaryColor READ themeSecondaryColor NOTIFY themePaletteChanged)
    Q_PROPERTY(QString themeTertiaryColor READ themeTertiaryColor NOTIFY themePaletteChanged)
    Q_PROPERTY(int brightness READ brightness NOTIFY lightingChanged)
    Q_PROPERTY(int speed READ speed NOTIFY lightingChanged)

    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanTimeMs READ scanTimeMs NOTIFY scanningChanged)
    Q_PROPERTY(bool hasWriteErrors READ hasWriteErrors NOTIFY previewColorsChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY daemonConnectedChanged)

public:
    explicit Backend(Theme *theme = nullptr,
                     std::unique_ptr<HardwareScanner> scanner = nullptr,
                     const QString &configDirOverride = {},
                     bool autoScan = true,
                     bool headlessMode = false,
                     bool dryRun = false,
                     bool enableDaemonClient = false,
                     QObject *parent = nullptr);
    ~Backend() override;

    QVariantList devices() const;
    QVariantMap previewColors() const { return m_previewColors; }
    QVariantMap deviceErrors() const { return m_deviceErrors; }
    QVariantList diagnostics() const;
    QVariantList profiles() const;
    QVariantList themePaletteSwatches() const;
    QVariantList activeColors() const;
    QVariantList availableThemeColors() const;

    int deviceCount() const;
    int totalLeds() const;
    int selectedDeviceIndex() const { return m_selectedDeviceIndex; }
    void setSelectedDeviceIndex(int index);

    int activeEffect() const { return static_cast<int>(m_effect); }
    QString activeEffectKey() const { return effectIdToString(m_effect); }
    bool lightsOn() const { return m_effect != EffectId::Off; }
    bool themeSync() const { return m_effect == EffectId::ThemeSync; }
    bool themeSymphony() const { return m_effect == EffectId::ThemeSymphony; }
    bool useThemeColors() const { return m_useThemeColors; }
    QString primaryColor() const { return m_primary.toHex(); }
    QString secondaryColor() const { return m_secondary.toHex(); }
    QString themeAccentColor() const { return m_themeRoles.accent.toHex(); }
    QString themeSecondaryColor() const { return m_themeRoles.secondary.toHex(); }
    QString themeTertiaryColor() const { return m_themeRoles.tertiary.toHex(); }
    int brightness() const { return m_brightness; }
    int speed() const { return m_speed; }

    bool scanning() const { return m_scanning; }
    int scanTimeMs() const { return m_scanTimeMs; }
    bool hasWriteErrors() const { return !m_deviceErrors.isEmpty(); }
    bool daemonConnected() const { return m_remoteMode; }
    double animationPhase() const { return m_animPhase; }

    QString configPath() const;
    void setStatusFilePath(const QString &path) { m_statusFilePath = path; }
    void setStaticThemeRoles(const ThemeRoles &roles);
    void setStaticThemeColors(const RgbColor &accent, const RgbColor &secondary);

    // Full JSON state snapshot used by daemon IPC, CLI `--json`, and bar applet `status.json`.
    QJsonObject stateJson() const;

    // Finds a detected device ID by exact ID or case-insensitive name substring.
    QString findDeviceId(const QString &query) const;

    // Synchronous scan helper used by headless CLI, daemon startup, and unit tests.
    void scanHardwareSync(bool applyImmediately = true);

    // Synchronous frame push used by headless CLI and unit tests; returns false if any enabled device failed.
    bool flushHardwareSync();

    // Flushes any debounced config save and status file immediately.
    void saveConfigNow();
    void writeStatusFileNow() const;

    Q_INVOKABLE void scanHardware();
    Q_INVOKABLE void toggleLights();
    Q_INVOKABLE void lightsOff();
    Q_INVOKABLE void enableThemeSync();
    Q_INVOKABLE void enableThemeSymphony();
    Q_INVOKABLE void setUseThemeColors(bool useTheme);
    Q_INVOKABLE void setEffect(int effectIndex);
    Q_INVOKABLE void setEffectByName(const QString &name);
    Q_INVOKABLE void setPrimaryColor(const QString &hex);
    Q_INVOKABLE void setSecondaryColor(const QString &hex);
    Q_INVOKABLE void addColor(const QString &hexOrKey = {});
    Q_INVOKABLE void removeColor(int index);
    Q_INVOKABLE void setColorAt(int index, const QString &hexOrKey);
    Q_INVOKABLE void setBrightness(int percent);
    Q_INVOKABLE void setSpeed(int percent);

    Q_INVOKABLE void setDeviceSync(const QString &deviceId, bool sync);
    Q_INVOKABLE void setDeviceEnabled(const QString &deviceId, bool enabled);
    Q_INVOKABLE void setDeviceEffect(const QString &deviceId, int effectIndex);
    Q_INVOKABLE void setDeviceEffectByName(const QString &deviceId, const QString &name);
    Q_INVOKABLE void setDeviceColorSource(const QString &deviceId, const QString &source);
    Q_INVOKABLE void setDeviceThemeRole(const QString &deviceId, const QString &role);
    Q_INVOKABLE void setDeviceCustomColor(const QString &deviceId, const QString &hex);
    Q_INVOKABLE void setDeviceCustomSecondaryColor(const QString &deviceId, const QString &hex);
    Q_INVOKABLE void addDeviceColor(const QString &deviceId, const QString &hexOrKey = {});
    Q_INVOKABLE void removeDeviceColor(const QString &deviceId, int index);
    Q_INVOKABLE void setDeviceColorAt(const QString &deviceId, int index, const QString &hexOrKey);
    Q_INVOKABLE void setDeviceSpeed(const QString &deviceId, int speed);
    Q_INVOKABLE void applyDeviceSettingsToCategory(const QString &deviceId);
    Q_INVOKABLE void resetAllDevicesToSync();
    Q_INVOKABLE void resizeDeviceZone(const QString &deviceId, int zoneIndex, int newCount);

    Q_INVOKABLE bool saveProfile(const QString &name);
    Q_INVOKABLE bool applyProfile(const QString &name);
    Q_INVOKABLE bool deleteProfile(const QString &name);

signals:
    void devicesChanged();
    void previewColorsChanged();
    void diagnosticsChanged();
    void profilesChanged();
    void themePaletteChanged();
    void selectedDeviceIndexChanged();
    void lightingChanged();
    void scanningChanged();
    void daemonConnectedChanged();

private:
    struct SavedDeviceOverride {
        bool hasEnabled = false;
        bool enabled = true;
        bool hasSync = false;
        bool syncWithGlobal = true;
        bool hasEffect = false;
        EffectId effect = EffectId::Static;
        bool hasColorSource = false;
        ColorSource colorSource = ColorSource::Theme;
        bool hasThemeRole = false;
        ThemeRole themeRole = ThemeRole::Accent;
        bool hasThemeKeys = false;
        QStringList themeColorKeys;
        bool hasCustomColor = false;
        RgbColor customColor{255, 0, 255};
        bool hasCustomSecondary = false;
        RgbColor customSecondary{255, 255, 0};
        bool hasCustomColors = false;
        QVector<RgbColor> customColors;
        bool hasSpeed = false;
        int speed = 50;
        QMap<QString, int> zoneSizes;
    };

    struct FrameReport {
        QVariantMap previewColors;
        QVariantMap deviceErrors;
        bool allSucceeded = true;
    };

    bool tryConnectDaemon();
    void sendDaemonCommand(const QJsonObject &cmd);
    void applyRemoteState(const QJsonObject &stateObj);
    void applyRemotePreview(const QJsonObject &msg);

    void loadConfig();
    void saveConfig() const;
    void scheduleConfigSave();
    void syncThemeColors();
    void applySavedOverridesLocked(const QMap<QString, SavedDeviceOverride> &overrides);
    FrameReport applyFrameNowLocked(const EffectParams &params,
                                    const ThemeRoles &themeRoles,
                                    bool useThemeColors,
                                    const QStringList &globalThemeKeys,
                                    const QVector<RgbColor> &globalCustomColors,
                                    const QMap<QString, SavedDeviceOverride> &overrides,
                                    double globalPhase,
                                    const QMap<QString, double> &devicePhases);
    void scheduleHardwarePush();
    void updateAnimationTimer();
    void advanceAnimationPhase();
    bool needsAnimation() const;
    EffectParams currentEffectParams() const;
    void notifyStateUpdated();

    Theme *m_theme = nullptr;
    std::unique_ptr<HardwareScanner> m_scanner;
    QString m_configDir;
    QString m_statusFilePath;
    bool m_headlessMode = false;
    bool m_dryRun = false;

    // Optional live daemon client (used by GUI when `kira-rgb daemon` is running).
    bool m_remoteMode = false;
    QLocalSocket *m_remoteSocket = nullptr;
    QByteArray m_remoteBuffer;
    QVariantList m_remoteDevices;
    QVariantList m_remoteDiagnostics;
    QVariantList m_remoteProfiles;
    QVariantList m_remoteActiveColors;
    int m_remoteTotalLeds = 0;

    mutable QMutex m_hwMutex;
    std::vector<std::unique_ptr<RgbDevice>> m_devices;
    QVector<RgbDeviceInfo> m_deviceSnapshots;
    QVariantMap m_previewColors;
    QVariantMap m_deviceErrors;
    QVector<HardwareDiagnostic> m_diagnostics;
    QVector<HardwareDiagnostic> m_configDiagnostics;
    QMap<QString, SavedDeviceOverride> m_savedOverrides;
    QVector<LightingProfile> m_profiles;

    EffectId m_effect = EffectId::ThemeSymphony;
    EffectId m_lastOnEffect = EffectId::ThemeSymphony;
    bool m_useThemeColors = true;
    RgbColor m_primary{255, 0, 255};
    RgbColor m_secondary{255, 255, 0};
    QStringList m_themeColorKeys = {QStringLiteral("accent"), QStringLiteral("secondary")};
    QVector<RgbColor> m_customColors = {{255, 0, 255}, {255, 255, 0}};
    ThemeRoles m_themeRoles;
    int m_brightness = 100;
    int m_speed = 50;

    int m_selectedDeviceIndex = 0; // 0 = All Devices; 1..N = individual device
    bool m_scanning = false;
    int m_scanTimeMs = 0;

    QTimer m_animTimer;
    QTimer m_keepAliveTimer;
    QTimer m_saveTimer;
    QElapsedTimer m_phaseClock;
    double m_animPhase = 0.0;
    QMap<QString, double> m_devicePhases;

    QThread m_workerThread;
    QObject *m_worker = nullptr;
    bool m_pushQueued = false;
    bool m_pushDirty = false;
    std::atomic<bool> m_shuttingDown{false};
};
