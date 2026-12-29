#pragma once

#include "rgb_types.h"

#include <QColor>
#include <QHash>
#include <QStringList>
#include <QVector>

struct ThemeRoles {
    RgbColor accent{255, 214, 10};
    RgbColor secondary{122, 162, 247};
    RgbColor tertiary{187, 154, 247};
    QVector<RgbColor> palette;
    QHash<QString, RgbColor> namedColors;
    QStringList orderedKeys;
};

struct SymphonyAssignment {
    EffectId effect = EffectId::Aurora;
    ThemeRole role = ThemeRole::Accent;
    QStringList themeKeys = {QStringLiteral("accent"), QStringLiteral("secondary")};
    int speed = 45;
};

struct EffectParams {
    EffectId effect = EffectId::ThemeSymphony;
    RgbColor primary{255, 0, 255};
    RgbColor secondary{255, 255, 0};
    RgbColor themeAccent{255, 214, 10};
    RgbColor themeSecondary{122, 162, 247};
    RgbColor themeTertiary{187, 154, 247};
    QVector<RgbColor> palette; // Active color stops (defaults to 2: Primary + Secondary; user can add/remove)
    int brightness = 100;      // 0..100
    int speed = 50;            // 1..100
    uint32_t deviceSeed = 0;   // Deterministic offset per controller so sibling RAM sticks cascade naturally
};

// Derives distinct Primary (Accent), Secondary, Tertiary, named theme roles, and vivid Palette from colors.toml.
ThemeRoles deriveThemeRoles(const QHash<QString, QColor> &colors);

// Resolves a single theme color key ("accent", "secondary", "tertiary", "blue", etc.) to live RGB.
RgbColor resolveThemeKey(const ThemeRoles &roles, const QString &key);

// Resolves an active list of theme keys or custom colors into concrete RGB stops (always non-empty).
QVector<RgbColor> resolveActiveColors(ColorSource source,
                                      const QStringList &themeKeys,
                                      const QVector<RgbColor> &customColors,
                                      const ThemeRoles &themeRoles);

// Default 2-color Theme Symphony assignment by hardware category (Primary + Secondary by default).
SymphonyAssignment defaultSymphonyForCategory(DeviceCategory category);

// Applies an explicit list of color stops (2 by default, expandable/removable by user) to EffectParams.
void applyColorStops(EffectParams &params, const QVector<RgbColor> &stops, const ThemeRoles &themeRoles);

// Resolves a legacy single ThemeRole into a 2-color (or full palette) stop list on EffectParams.
void applyRolePalette(EffectParams &params,
                      ColorSource source,
                      ThemeRole role,
                      const ThemeRoles &themeRoles,
                      const RgbColor &customPrimary,
                      const RgbColor &customSecondary);

// Maps UI speed (1..100) to animation cycles per second (~0.10..1.60 Hz).
double effectSpeedRate(int speed);

// Pure deterministic frame renderer taking accumulated animation phase (in cycles).
// Using integrated phase prevents visual jumps when the user drags the Speed slider.
QVector<RgbColor> renderEffectPhase(int ledCount, double phaseCycles, const EffectParams &params);

// Convenience helper converting wall-clock seconds at constant params.speed into phaseCycles.
QVector<RgbColor> renderEffectFrame(int ledCount, double timeSec, const EffectParams &params);

// Converts HSV (h in [0, 1), s in [0, 1], v in [0, 1]) to RgbColor.
RgbColor hsvToRgb(double h, double s, double v);

// Linearly blends two colors with t in [0, 1].
RgbColor blendRgb(const RgbColor &a, const RgbColor &b, double t);

// Samples a smoothly wrapping multi-stop color palette at position t in [0, 1).
RgbColor samplePalette(const QVector<RgbColor> &palette, double t);
