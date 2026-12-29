#pragma once

#include "effects_engine.h"
#include "rgb_driver.h"
#include "rgb_types.h"

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVariantList>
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
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)

public:
    explicit Backend(Theme *theme = nullptr,
                     std::unique_ptr<HardwareScanner> scanner = nullptr,
                     const QString &configDirOverride = {},
                     bool autoScan = true,
                     QObject *parent = nullptr);
    ~Backend() override;

    QVariantList devices() const;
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
    QString statusText() const { return m_statusText; }

    QString configPath() const;

    // Synchronous scan helper used by headless CLI and unit tests.
    void scanHardwareSync(bool applyImmediately = true);

    // Synchronous frame push used by headless CLI and unit tests.
    void flushHardwareSync();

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
    void diagnosticsChanged();
    void profilesChanged();
    void themePaletteChanged();
    void selectedDeviceIndexChanged();
    void lightingChanged();
    void scanningChanged();
    void statusTextChanged();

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

    void loadConfig();
    void saveConfig() const;
    void syncThemeColors();
    void applySavedOverridesLocked();
    void applyFrameNowLocked(double timeSec);
    void scheduleHardwarePush();
    void updateAnimationTimer();
    void setStatus(const QString &msg);
    EffectParams currentEffectParams() const;

    Theme *m_theme = nullptr;
    std::unique_ptr<HardwareScanner> m_scanner;
    QString m_configDir;

    mutable QMutex m_hwMutex;
    std::vector<std::unique_ptr<RgbDevice>> m_devices;
    QVector<RgbDeviceInfo> m_deviceSnapshots;
    QVector<HardwareDiagnostic> m_diagnostics;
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
    QString m_statusText;

    QTimer m_animTimer;
    QTimer m_keepAliveTimer;
    QElapsedTimer m_animClock;

    QThread m_workerThread;
    QObject *m_worker = nullptr;
    bool m_pushQueued = false;
    bool m_shuttingDown = false;
};
