#pragma once

#include "rgb_types.h"

#include <QVector>

struct EffectParams {
    EffectId effect = EffectId::ThemeSync;
    RgbColor primary{255, 0, 255};
    RgbColor secondary{255, 255, 0};
    RgbColor themeAccent{255, 214, 10};
    RgbColor themeSecondary{122, 162, 247};
    int brightness = 100; // 0..100
    int speed = 50;       // 1..100
};

// Pure deterministic frame renderer shared by the live engine, preview swatches, and unit tests.
QVector<RgbColor> renderEffectFrame(int ledCount, double timeSec, const EffectParams &params);

// Converts HSV (h in [0, 1), s in [0, 1], v in [0, 1]) to RgbColor.
RgbColor hsvToRgb(double h, double s, double v);

// Linearly blends two colors with t in [0, 1].
RgbColor blendRgb(const RgbColor &a, const RgbColor &b, double t);
