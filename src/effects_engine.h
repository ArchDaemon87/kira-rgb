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

// Maps UI speed (1..100) to animation cycles per second (~0.12..1.60 Hz).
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
