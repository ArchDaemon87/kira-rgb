#include "effects_engine.h"

#include <QtMath>
#include <algorithm>
#include <cmath>

double effectSpeedRate(int speed) {
    return 0.10 + (qBound(1, speed, 100) / 100.0) * 1.50;
}

RgbColor hsvToRgb(double h, double s, double v) {
    h = std::fmod(h, 1.0);
    if (h < 0.0)
        h += 1.0;
    s = std::clamp(s, 0.0, 1.0);
    v = std::clamp(v, 0.0, 1.0);

    const double c = v * s;
    const double x = c * (1.0 - std::fabs(std::fmod(h * 6.0, 2.0) - 1.0));
    const double m = v - c;

    double r = 0.0, g = 0.0, b = 0.0;
    const int sector = static_cast<int>(h * 6.0) % 6;
    switch (sector) {
    case 0: r = c; g = x; b = 0; break;
    case 1: r = x; g = c; b = 0; break;
    case 2: r = 0; g = c; b = x; break;
    case 3: r = 0; g = x; b = c; break;
    case 4: r = x; g = 0; b = c; break;
    case 5: r = c; g = 0; b = x; break;
    }

    return {
        static_cast<uint8_t>(std::lround((r + m) * 255.0)),
        static_cast<uint8_t>(std::lround((g + m) * 255.0)),
        static_cast<uint8_t>(std::lround((b + m) * 255.0)),
    };
}

RgbColor blendRgb(const RgbColor &a, const RgbColor &b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return {
        static_cast<uint8_t>(std::lround(a.r + (b.r - a.r) * t)),
        static_cast<uint8_t>(std::lround(a.g + (b.g - a.g) * t)),
        static_cast<uint8_t>(std::lround(a.b + (b.b - a.b) * t)),
    };
}

QVector<RgbColor> renderEffectPhase(int ledCount, double phaseCycles, const EffectParams &params) {
    QVector<RgbColor> out;
    if (ledCount <= 0)
        return out;
    out.resize(ledCount);

    const int bright = qBound(0, params.brightness, 100);
    if (params.effect == EffectId::Off || bright == 0) {
        out.fill({0, 0, 0});
        return out;
    }

    switch (params.effect) {
    case EffectId::Off:
        out.fill({0, 0, 0});
        break;

    case EffectId::ThemeSync:
        out.fill(params.themeAccent.scaled(bright));
        break;

    case EffectId::Static:
        out.fill(params.primary.scaled(bright));
        break;

    case EffectId::Breathing: {
        // Start slightly lit at phase 0 so single-frame previews aren't pitch black, pulsing smoothly 0..1.
        const double wave = 0.5 + 0.5 * std::cos(phaseCycles * 2.0 * M_PI * 0.5);
        const RgbColor c = blendRgb({0, 0, 0}, params.primary, wave).scaled(bright);
        out.fill(c);
        break;
    }

    case EffectId::RainbowWave: {
        const double v = bright / 100.0;
        const double denom = static_cast<double>(std::max(1, ledCount));
        for (int i = 0; i < ledCount; ++i) {
            const double hue = static_cast<double>(i) / denom - phaseCycles * 0.35;
            out[i] = hsvToRgb(hue, 1.0, v);
        }
        break;
    }

    case EffectId::SpectrumCycle: {
        const double v = bright / 100.0;
        const RgbColor c = hsvToRgb(phaseCycles * 0.20, 1.0, v);
        out.fill(c);
        break;
    }

    case EffectId::ColorShift: {
        const double t = 0.5 - 0.5 * std::cos(phaseCycles * 2.0 * M_PI * 0.35);
        const RgbColor c = blendRgb(params.primary, params.secondary, t).scaled(bright);
        out.fill(c);
        break;
    }

    case EffectId::Runway: {
        const double denom = static_cast<double>(std::max(1, ledCount));
        const double shift = phaseCycles * 0.60;
        for (int i = 0; i < ledCount; ++i) {
            const double pos = static_cast<double>(i) / denom - shift;
            const double t = 0.5 + 0.5 * std::sin(pos * 2.0 * M_PI);
            out[i] = blendRgb(params.primary, params.secondary, t).scaled(bright);
        }
        break;
    }
    }

    return out;
}

QVector<RgbColor> renderEffectFrame(int ledCount, double timeSec, const EffectParams &params) {
    return renderEffectPhase(ledCount, timeSec * effectSpeedRate(params.speed), params);
}
