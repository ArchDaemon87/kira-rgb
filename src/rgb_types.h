#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <cstdint>

struct RgbColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const RgbColor &o) const {
        return r == o.r && g == o.g && b == o.b;
    }
    bool operator!=(const RgbColor &o) const { return !(*this == o); }

    QColor toQColor() const { return QColor(r, g, b); }
    QString toHex() const { return toQColor().name(QColor::HexRgb).toUpper(); }

    static RgbColor fromQColor(const QColor &c) {
        if (!c.isValid())
            return {0, 0, 0};
        return {
            static_cast<uint8_t>(c.red()),
            static_cast<uint8_t>(c.green()),
            static_cast<uint8_t>(c.blue()),
        };
    }

    static RgbColor fromHex(const QString &hex, RgbColor fallback = {0, 0, 0}, bool *ok = nullptr) {
        QString s = hex.trimmed();
        if (s.startsWith('#'))
            s = s.mid(1);
        if (s.size() != 6 && s.size() != 3) {
            if (ok) *ok = false;
            return fallback;
        }
        for (QChar ch : s) {
            if (!ch.isDigit() && !(ch.toLower() >= 'a' && ch.toLower() <= 'f')) {
                if (ok) *ok = false;
                return fallback;
            }
        }
        const QColor c('#' + s);
        if (!c.isValid()) {
            if (ok) *ok = false;
            return fallback;
        }
        if (ok) *ok = true;
        return fromQColor(c);
    }

    RgbColor scaled(int brightnessPercent) const {
        const int clamped = qBound(0, brightnessPercent, 100);
        return {
            static_cast<uint8_t>((int(r) * clamped) / 100),
            static_cast<uint8_t>((int(g) * clamped) / 100),
            static_cast<uint8_t>((int(b) * clamped) / 100),
        };
    }
};

enum class DeviceCategory {
    Motherboard,
    Gpu,
    Memory,
    FanHub,
    Cooler,
    LedStrip,
    Peripheral,
    SystemLed,
};

inline QString categoryKey(DeviceCategory cat) {
    switch (cat) {
    case DeviceCategory::Motherboard: return QStringLiteral("motherboard");
    case DeviceCategory::Gpu:         return QStringLiteral("gpu");
    case DeviceCategory::Memory:      return QStringLiteral("memory");
    case DeviceCategory::FanHub:      return QStringLiteral("fanhub");
    case DeviceCategory::Cooler:      return QStringLiteral("cooler");
    case DeviceCategory::LedStrip:    return QStringLiteral("ledstrip");
    case DeviceCategory::Peripheral:  return QStringLiteral("peripheral");
    case DeviceCategory::SystemLed:   return QStringLiteral("systemled");
    }
    return QStringLiteral("ledstrip");
}

enum class ColorSource {
    Theme = 0,
    Custom = 1,
};

inline QString colorSourceToString(ColorSource src) {
    return src == ColorSource::Custom ? QStringLiteral("custom") : QStringLiteral("theme");
}

inline ColorSource colorSourceFromString(const QString &s, bool *ok = nullptr) {
    const QString k = s.trimmed().toLower();
    if (k == "theme" || k == "omarchy") {
        if (ok) *ok = true;
        return ColorSource::Theme;
    }
    if (k == "custom" || k == "manual") {
        if (ok) *ok = true;
        return ColorSource::Custom;
    }
    if (ok) *ok = false;
    return ColorSource::Theme;
}

enum class ThemeRole {
    Accent = 0,
    Secondary = 1,
    Tertiary = 2,
    Palette = 3,
};

inline QString themeRoleToString(ThemeRole role) {
    switch (role) {
    case ThemeRole::Accent:    return QStringLiteral("accent");
    case ThemeRole::Secondary: return QStringLiteral("secondary");
    case ThemeRole::Tertiary:  return QStringLiteral("tertiary");
    case ThemeRole::Palette:   return QStringLiteral("palette");
    }
    return QStringLiteral("accent");
}

inline ThemeRole themeRoleFromString(const QString &s, bool *ok = nullptr) {
    const QString k = s.trimmed().toLower();
    auto match = [&](ThemeRole r) {
        if (ok) *ok = true;
        return r;
    };
    if (k == "accent" || k == "primary" || k == "main") return match(ThemeRole::Accent);
    if (k == "secondary" || k == "second")              return match(ThemeRole::Secondary);
    if (k == "tertiary" || k == "third")                return match(ThemeRole::Tertiary);
    if (k == "palette" || k == "all" || k == "multi")   return match(ThemeRole::Palette);
    if (ok) *ok = false;
    return ThemeRole::Accent;
}

enum class EffectId {
    Off = 0,
    ThemeSync = 1,
    Static = 2,
    Breathing = 3,
    RainbowWave = 4,
    SpectrumCycle = 5,
    ColorShift = 6,
    Runway = 7,
    ThemeSymphony = 8,
    GradientWave = 9,
    Comet = 10,
    Rain = 11,
    StarryNight = 12,
    Aurora = 13,
    Visor = 14,
    Marquee = 15,
    Plasma = 16,
};

inline QString effectIdToString(EffectId id) {
    switch (id) {
    case EffectId::Off:           return QStringLiteral("off");
    case EffectId::ThemeSync:     return QStringLiteral("theme");
    case EffectId::Static:        return QStringLiteral("static");
    case EffectId::Breathing:     return QStringLiteral("breathing");
    case EffectId::RainbowWave:   return QStringLiteral("rainbow");
    case EffectId::SpectrumCycle: return QStringLiteral("spectrum");
    case EffectId::ColorShift:    return QStringLiteral("shift");
    case EffectId::Runway:        return QStringLiteral("runway");
    case EffectId::ThemeSymphony: return QStringLiteral("symphony");
    case EffectId::GradientWave:  return QStringLiteral("gradient");
    case EffectId::Comet:         return QStringLiteral("comet");
    case EffectId::Rain:          return QStringLiteral("rain");
    case EffectId::StarryNight:   return QStringLiteral("starry");
    case EffectId::Aurora:        return QStringLiteral("aurora");
    case EffectId::Visor:         return QStringLiteral("visor");
    case EffectId::Marquee:       return QStringLiteral("marquee");
    case EffectId::Plasma:        return QStringLiteral("plasma");
    }
    return QStringLiteral("off");
}

inline EffectId effectIdFromString(const QString &name, bool *ok = nullptr) {
    const QString s = name.trimmed().toLower();
    auto match = [&](EffectId id) {
        if (ok) *ok = true;
        return id;
    };
    if (s == "off" || s == "black")                                return match(EffectId::Off);
    if (s == "symphony" || s == "themesymphony" || s == "multi")   return match(EffectId::ThemeSymphony);
    if (s == "theme" || s == "themesync")                          return match(EffectId::ThemeSync);
    if (s == "static" || s == "solid" || s == "direct")            return match(EffectId::Static);
    if (s == "breathing" || s == "breathe")                        return match(EffectId::Breathing);
    if (s == "gradient" || s == "gradientwave" || s == "gradient_wave") return match(EffectId::GradientWave);
    if (s == "comet" || s == "meteor")                             return match(EffectId::Comet);
    if (s == "rain" || s == "matrix" || s == "droplets")           return match(EffectId::Rain);
    if (s == "starry" || s == "starrynight" || s == "starry_night" || s == "sparkle") return match(EffectId::StarryNight);
    if (s == "aurora" || s == "northernlights")                    return match(EffectId::Aurora);
    if (s == "visor" || s == "scanner" || s == "kitt")             return match(EffectId::Visor);
    if (s == "marquee" || s == "chase")                            return match(EffectId::Marquee);
    if (s == "plasma" || s == "swirl")                             return match(EffectId::Plasma);
    if (s == "rainbow" || s == "rainbowwave" || s == "wave")       return match(EffectId::RainbowWave);
    if (s == "spectrum" || s == "spectrumcycle" || s == "cycle")   return match(EffectId::SpectrumCycle);
    if (s == "shift" || s == "colorshift" || s == "color_shift")   return match(EffectId::ColorShift);
    if (s == "runway")                                             return match(EffectId::Runway);
    if (ok) *ok = false;
    return EffectId::Static;
}

inline bool effectIsAnimated(EffectId id) {
    switch (id) {
    case EffectId::Breathing:
    case EffectId::RainbowWave:
    case EffectId::SpectrumCycle:
    case EffectId::ColorShift:
    case EffectId::Runway:
    case EffectId::ThemeSymphony:
    case EffectId::GradientWave:
    case EffectId::Comet:
    case EffectId::Rain:
    case EffectId::StarryNight:
    case EffectId::Aurora:
    case EffectId::Visor:
    case EffectId::Marquee:
    case EffectId::Plasma:
        return true;
    case EffectId::Off:
    case EffectId::ThemeSync:
    case EffectId::Static:
        return false;
    }
    return false;
}

struct RgbZone {
    QString id;
    QString name;
    int ledCount = 0;
    int minLeds = 0;
    int maxLeds = 0;
    bool resizable = false;
};

struct RgbDeviceInfo {
    QString id;            // Stable key across boots when possible (driver:serial or driver:bus)
    QString name;
    QString vendor;
    QString driver;
    DeviceCategory category = DeviceCategory::LedStrip;
    QString transport;     // "USB HID", "I2C SMBus", "Sysfs"
    QString location;      // e.g. "/dev/hidraw8", "/dev/i2c-1 @ 0x58"
    QString firmware;
    QString serial;
    QVector<RgbZone> zones;
    bool autoConfigured = true;
    bool enabled = true;
    bool syncWithGlobal = true;
    EffectId deviceEffect = EffectId::Static;
    ColorSource colorSource = ColorSource::Theme;
    ThemeRole themeRole = ThemeRole::Accent;
    QStringList themeColorKeys = {QStringLiteral("accent"), QStringLiteral("secondary")};
    RgbColor customColor{255, 0, 255};
    RgbColor customSecondaryColor{255, 255, 0};
    QVector<RgbColor> customColors = {{255, 0, 255}, {255, 255, 0}};
    int deviceSpeed = 50;
    RgbColor previewColor{0, 0, 0};
    bool writeOk = true;
    QString lastError;

    int totalLeds() const {
        int total = 0;
        for (const auto &z : zones)
            total += z.ledCount;
        return total;
    }
};

struct HardwareDiagnostic {
    QString severity; // "info", "warning", "error"
    QString source;   // Device or subsystem name
    QString message;  // Human-readable explanation
    QString hint;     // Actionable fix (e.g. udev/i2c hint)
};
