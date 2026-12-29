#pragma once

#include "rgb_types.h"

#include <QColor>
#include <QHash>
#include <QVector>

struct ThemeRoles {
    RgbColor accent{255, 214, 10};
    RgbColor secondary{122, 162, 247};
    RgbColor tertiary{187, 154, 247};
    QVector<RgbColor> palette;
};

struct SymphonyAssignment {
    EffectId effect = EffectId::Aurora;
    ThemeRole role = ThemeRole::Accent;
    int speed = 45;
};

struct EffectParams {
    EffectId effect = EffectId::ThemeSymphony;
    RgbColor primary{255, 0, 255};
    RgbColor secondary{255, 255, 0};
    RgbColor themeAccent{255, 214, 10};
    RgbColor themeSecondary{122, 162, 247};
    RgbColor themeTertiary{187, 154, 247};
    QVector<RgbColor> palette; // Active multi-stop palette (theme palette or primary/secondary)
    int brightness = 100;      // 0..100
    int speed = 50;            // 1..100
    uint32_t deviceSeed = 0;   // Deterministic offset per controller so sibling RAM sticks cascade naturally
};

// Derives distinct Primary (Accent), Secondary, Tertiary, and full vivid Palette from an Omarchy colors.toml map.
ThemeRoles deriveThemeRoles(const QHash<QString, QColor> &colors);

// Default multi-color Theme Symphony assignment by hardware category (customizable per device).
SymphonyAssignment defaultSymphonyForCategory(DeviceCategory category);

// Resolves the active primary, secondary, and multi-stop palette for a given color source and theme role.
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
