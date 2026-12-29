#pragma once

#include "effects_engine.h"
#include "rgb_driver.h"
#include "rgb_types.h"

#include <QElapsedTimer>
#include <QEventLoopLocker>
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
    RgbColor primary{255, 0, 255};
    RgbColor secondary{255, 255, 0};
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

    Q_PROPERTY(int deviceCount READ deviceCount NOTIFY devicesChanged)
    Q_PROPERTY(int totalLeds READ totalLeds NOTIFY devicesChanged)
    Q_PROPERTY(int selectedDeviceIndex READ selectedDeviceIndex WRITE setSelectedDeviceIndex NOTIFY selectedDeviceIndexChanged)

    Q_PROPERTY(int activeEffect READ activeEffect NOTIFY lightingChanged)
    Q_PROPERTY(QString activeEffectKey READ activeEffectKey NOTIFY lightingChanged)
    Q_PROPERTY(bool lightsOn READ lightsOn NOTIFY lightingChanged)
    Q_PROPERTY(bool themeSync READ themeSync NOTIFY lightingChanged)
    Q_PROPERTY(QString primaryColor READ primaryColor NOTIFY lightingChanged)
    Q_PROPERTY(QString secondaryColor READ secondaryColor NOTIFY lightingChanged)
    Q_PROPERTY(int brightness READ brightness NOTIFY lightingChanged)
    Q_PROPERTY(int speed READ speed NOTIFY lightingChanged)

    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanTimeMs READ scanTimeMs NOTIFY scanningChanged)
    Q_PROPERTY(bool hasWriteErrors READ hasWriteErrors NOTIFY previewColorsChanged)

public:
    explicit Backend(Theme *theme = nullptr,
                     std::unique_ptr<HardwareScanner> scanner = nullptr,
                     const QString &configDirOverride = {},
                     bool autoScan = true,
                     bool headlessMode = false,
                     bool dryRun = false,
                     QObject *parent = nullptr);
    ~Backend() override;

    QVariantList devices() const;
    QVariantMap previewColors() const { return m_previewColors; }
    QVariantMap deviceErrors() const { return m_deviceErrors; }
    QVariantList diagnostics() const;
    QVariantList profiles() const;
    QVariantList themePaletteSwatches() const;

    int deviceCount() const;
    int totalLeds() const;
    int selectedDeviceIndex() const { return m_selectedDeviceIndex; }
    void setSelectedDeviceIndex(int index);

    int activeEffect() const { return static_cast<int>(m_effect); }
    QString activeEffectKey() const { return effectIdToString(m_effect); }
    bool lightsOn() const { return m_effect != EffectId::Off; }
    bool themeSync() const { return m_effect == EffectId::ThemeSync; }
    QString primaryColor() const { return m_primary.toHex(); }
    QString secondaryColor() const { return m_secondary.toHex(); }
    int brightness() const { return m_brightness; }
    int speed() const { return m_speed; }

    bool scanning() const { return m_scanning; }
    int scanTimeMs() const { return m_scanTimeMs; }
    bool hasWriteErrors() const { return !m_deviceErrors.isEmpty(); }
    double animationPhase() const { return m_animPhase; }

    QString configPath() const;
    void setStaticThemeColors(const RgbColor &accent, const RgbColor &secondary);

    // Finds a detected device ID by exact ID or case-insensitive name substring.
    QString findDeviceId(const QString &query) const;

    // Synchronous scan helper used by headless CLI and unit tests.
    void scanHardwareSync(bool applyImmediately = true);

    // Synchronous frame push used by headless CLI and unit tests; returns false if any enabled device failed.
    bool flushHardwareSync();

    // Flushes any debounced config save immediately.
    void saveConfigNow();

    Q_INVOKABLE void scanHardware();
    Q_INVOKABLE void toggleLights();
    Q_INVOKABLE void lightsOff();
    Q_INVOKABLE void enableThemeSync();
    Q_INVOKABLE void setEffect(int effectIndex);
    Q_INVOKABLE void setEffectByName(const QString &name);
    Q_INVOKABLE void setPrimaryColor(const QString &hex);
    Q_INVOKABLE void setSecondaryColor(const QString &hex);
    Q_INVOKABLE void setBrightness(int percent);
    Q_INVOKABLE void setSpeed(int percent);

    Q_INVOKABLE void setDeviceSync(const QString &deviceId, bool sync);
    Q_INVOKABLE void setDeviceEnabled(const QString &deviceId, bool enabled);
    Q_INVOKABLE void setDeviceCustomColor(const QString &deviceId, const QString &hex);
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

private:
    struct SavedDeviceOverride {
        bool hasEnabled = false;
        bool enabled = true;
        bool hasSync = false;
        bool syncWithGlobal = true;
        bool hasCustomColor = false;
        RgbColor customColor{255, 0, 255};
        QMap<QString, int> zoneSizes;
    };

    struct FrameReport {
        QVariantMap previewColors;
        QVariantMap deviceErrors;
        bool allSucceeded = true;
    };

    void loadConfig();
    void saveConfig() const;
    void scheduleConfigSave();
    void syncThemeColors();
    void applySavedOverridesLocked(const QMap<QString, SavedDeviceOverride> &overrides);
    FrameReport applyFrameNowLocked(const EffectParams &params,
                                    const QMap<QString, SavedDeviceOverride> &overrides,
                                    double phaseCycles);
    void scheduleHardwarePush();
    void updateAnimationTimer();
    void advanceAnimationPhase();
    EffectParams currentEffectParams() const;

    Theme *m_theme = nullptr;
    std::unique_ptr<HardwareScanner> m_scanner;
    QString m_configDir;
    bool m_headlessMode = false;
    bool m_dryRun = false;

    mutable QMutex m_hwMutex;
    std::vector<std::unique_ptr<RgbDevice>> m_devices;
    QVector<RgbDeviceInfo> m_deviceSnapshots;
    QVariantMap m_previewColors;
    QVariantMap m_deviceErrors;
    QVector<HardwareDiagnostic> m_diagnostics;
    QVector<HardwareDiagnostic> m_configDiagnostics;
    QMap<QString, SavedDeviceOverride> m_savedOverrides;
    QVector<LightingProfile> m_profiles;

    EffectId m_effect = EffectId::ThemeSync;
    EffectId m_lastOnEffect = EffectId::ThemeSync;
    RgbColor m_primary{255, 0, 255};
    RgbColor m_secondary{255, 255, 0};
    RgbColor m_themeAccent{255, 214, 10};
    RgbColor m_themeSecondary{122, 162, 247};
    int m_brightness = 100;
    int m_speed = 50;

    int m_selectedDeviceIndex = 0; // 0 = All Devices (Synced); 1..N = individual device
    bool m_scanning = false;
    int m_scanTimeMs = 0;

    QTimer m_animTimer;
    QTimer m_keepAliveTimer;
    QTimer m_saveTimer;
    QElapsedTimer m_phaseClock;
    double m_animPhase = 0.0;

    QThread m_workerThread;
    QObject *m_worker = nullptr;
    bool m_pushQueued = false;
    bool m_pushDirty = false;
    std::atomic<bool> m_shuttingDown{false};
};
