#include "effects_engine.h"

#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {

double colorDistance(const RgbColor &a, const RgbColor &b) {
    const double dr = double(a.r) - double(b.r);
    const double dg = double(a.g) - double(b.g);
    const double db = double(a.b) - double(b.b);
    return std::sqrt(dr * dr + dg * dg + db * db);
}

bool isDistinctEnough(const RgbColor &candidate, const QVector<RgbColor> &existing, double minDist = 65.0) {
    for (const auto &c : existing) {
        if (colorDistance(candidate, c) < minDist)
            return false;
    }
    return true;
}

bool isVivid(const QColor &c) {
    if (!c.isValid())
        return false;
    return c.saturation() >= 45 && c.value() >= 70;
}

double wrap01(double v) {
    v = std::fmod(v, 1.0);
    return v < 0.0 ? v + 1.0 : v;
}

uint32_t hashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

double hashUnit(uint32_t a, uint32_t b) {
    return double(hashU32(a * 2654435761u ^ hashU32(b))) / double(0xFFFFFFFFu);
}

QVector<RgbColor> effectivePalette(const EffectParams &params) {
    if (!params.palette.isEmpty())
        return params.palette;
    QVector<RgbColor> fallback;
    fallback.append(params.primary);
    if (params.secondary != params.primary)
        fallback.append(params.secondary);
    return fallback;
}

} // namespace

ThemeRoles deriveThemeRoles(const QHash<QString, QColor> &colors) {
    ThemeRoles roles;

    const QColor rawAccent = colors.value(QStringLiteral("accent"), QColor(QStringLiteral("#FFD60A")));
    roles.accent = RgbColor::fromQColor(rawAccent.isValid() ? rawAccent : QColor(QStringLiteral("#FFD60A")));

    const QStringList secondaryOrder = {
        QStringLiteral("splash_accent"), QStringLiteral("magenta"), QStringLiteral("blue"),
        QStringLiteral("orange"),        QStringLiteral("cyan"),    QStringLiteral("red"),
        QStringLiteral("yellow"),        QStringLiteral("green"),
    };
    const QStringList tertiaryOrder = {
        QStringLiteral("magenta"),       QStringLiteral("blue"),    QStringLiteral("yellow"),
        QStringLiteral("red"),           QStringLiteral("green"),   QStringLiteral("orange"),
        QStringLiteral("cyan"),          QStringLiteral("splash_accent"),
    };

    QVector<RgbColor> picked;
    picked.append(roles.accent);
    roles.namedColors.insert(QStringLiteral("accent"), roles.accent);
    roles.orderedKeys.append(QStringLiteral("accent"));

    bool foundSecondary = false;
    for (const QString &key : secondaryOrder) {
        const QColor c = colors.value(key);
        if (!isVivid(c))
            continue;
        const RgbColor rgb = RgbColor::fromQColor(c);
        if (isDistinctEnough(rgb, picked)) {
            roles.secondary = rgb;
            picked.append(rgb);
            foundSecondary = true;
            break;
        }
    }
    if (!foundSecondary) {
        roles.secondary = RgbColor{122, 162, 247};
        if (isDistinctEnough(roles.secondary, picked, 20.0))
            picked.append(roles.secondary);
    }
    roles.namedColors.insert(QStringLiteral("secondary"), roles.secondary);
    roles.orderedKeys.append(QStringLiteral("secondary"));

    bool foundTertiary = false;
    for (const QString &key : tertiaryOrder) {
        const QColor c = colors.value(key);
        if (!isVivid(c))
            continue;
        const RgbColor rgb = RgbColor::fromQColor(c);
        if (isDistinctEnough(rgb, picked)) {
            roles.tertiary = rgb;
            picked.append(rgb);
            foundTertiary = true;
            break;
        }
    }
    if (!foundTertiary) {
        roles.tertiary = RgbColor{187, 154, 247};
        if (isDistinctEnough(roles.tertiary, picked, 20.0))
            picked.append(roles.tertiary);
    }
    roles.namedColors.insert(QStringLiteral("tertiary"), roles.tertiary);
    roles.orderedKeys.append(QStringLiteral("tertiary"));

    // Register all named theme colors and append any remaining distinct vivid colors to orderedKeys.
    for (const QString &key : secondaryOrder) {
        const QColor c = colors.value(key);
        if (!c.isValid())
            continue;
        const RgbColor rgb = RgbColor::fromQColor(c);
        roles.namedColors.insert(key, rgb);
        if (isVivid(c) && isDistinctEnough(rgb, picked, 45.0)) {
            picked.append(rgb);
            roles.orderedKeys.append(key);
        }
    }

    roles.palette = picked;
    return roles;
}

RgbColor resolveThemeKey(const ThemeRoles &roles, const QString &key) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("primary") || k == QStringLiteral("accent"))
        return roles.accent;
    if (k == QStringLiteral("secondary"))
        return roles.secondary;
    if (k == QStringLiteral("tertiary"))
        return roles.tertiary;
    if (roles.namedColors.contains(k))
        return roles.namedColors.value(k);
    // Allow literal hex values if stored in a mixed stop list.
    bool ok = false;
    const RgbColor hex = RgbColor::fromHex(k, roles.accent, &ok);
    return ok ? hex : roles.accent;
}

QVector<RgbColor> resolveActiveColors(ColorSource source,
                                      const QStringList &themeKeys,
                                      const QVector<RgbColor> &customColors,
                                      const ThemeRoles &themeRoles) {
    QVector<RgbColor> out;
    if (source == ColorSource::Custom) {
        out = customColors;
        if (out.isEmpty())
            out = {RgbColor{255, 0, 255}, RgbColor{255, 255, 0}};
        return out;
    }
    const QStringList keys = themeKeys.isEmpty()
                                 ? QStringList{QStringLiteral("accent"), QStringLiteral("secondary")}
                                 : themeKeys;
    out.reserve(keys.size());
    for (const QString &k : keys)
        out.append(resolveThemeKey(themeRoles, k));
    return out;
}

SymphonyAssignment defaultSymphonyForCategory(DeviceCategory category) {
    // Every category defaults to 2 colors (Primary + Secondary); users can add or remove additional colors.
    switch (category) {
    case DeviceCategory::Motherboard:
        return {EffectId::Aurora, ThemeRole::Accent,
                {QStringLiteral("accent"), QStringLiteral("secondary")}, 38};
    case DeviceCategory::Gpu:
        return {EffectId::GradientWave, ThemeRole::Secondary,
                {QStringLiteral("secondary"), QStringLiteral("accent")}, 45};
    case DeviceCategory::FanHub:
        return {EffectId::Breathing, ThemeRole::Secondary,
                {QStringLiteral("secondary"), QStringLiteral("accent")}, 40};
    case DeviceCategory::Memory:
        return {EffectId::Rain, ThemeRole::Accent,
                {QStringLiteral("accent"), QStringLiteral("secondary")}, 52};
    case DeviceCategory::Cooler:
        return {EffectId::Comet, ThemeRole::Accent,
                {QStringLiteral("accent"), QStringLiteral("secondary")}, 48};
    case DeviceCategory::LedStrip:
    case DeviceCategory::Peripheral:
    case DeviceCategory::SystemLed:
        return {EffectId::GradientWave, ThemeRole::Accent,
                {QStringLiteral("accent"), QStringLiteral("secondary")}, 45};
    }
    return {EffectId::GradientWave, ThemeRole::Accent,
            {QStringLiteral("accent"), QStringLiteral("secondary")}, 45};
}

void applyColorStops(EffectParams &params, const QVector<RgbColor> &stops, const ThemeRoles &themeRoles) {
    params.themeAccent = themeRoles.accent;
    params.themeSecondary = themeRoles.secondary;
    params.themeTertiary = themeRoles.tertiary;
    if (stops.isEmpty()) {
        params.primary = themeRoles.accent;
        params.secondary = themeRoles.secondary;
        params.palette = {themeRoles.accent, themeRoles.secondary};
        return;
    }
    params.primary = stops.first();
    params.secondary = (stops.size() >= 2) ? stops[1] : stops.first();
    params.palette = stops;
}

void applyRolePalette(EffectParams &params,
                      ColorSource source,
                      ThemeRole role,
                      const ThemeRoles &themeRoles,
                      const RgbColor &customPrimary,
                      const RgbColor &customSecondary) {
    if (source == ColorSource::Custom) {
        applyColorStops(params, {customPrimary, customSecondary}, themeRoles);
        return;
    }

    switch (role) {
    case ThemeRole::Accent:
        applyColorStops(params, {themeRoles.accent, themeRoles.secondary}, themeRoles);
        break;
    case ThemeRole::Secondary:
        applyColorStops(params, {themeRoles.secondary, themeRoles.accent}, themeRoles);
        break;
    case ThemeRole::Tertiary:
        applyColorStops(params, {themeRoles.tertiary, themeRoles.accent}, themeRoles);
        break;
    case ThemeRole::Palette:
        applyColorStops(params,
                        themeRoles.palette.isEmpty()
                            ? QVector<RgbColor>{themeRoles.accent, themeRoles.secondary}
                            : themeRoles.palette,
                        themeRoles);
        break;
    }
}

double effectSpeedRate(int speed) {
    return 0.10 + (qBound(1, speed, 100) / 100.0) * 1.50;
}

RgbColor hsvToRgb(double h, double s, double v) {
    h = wrap01(h);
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

RgbColor samplePalette(const QVector<RgbColor> &palette, double t) {
    if (palette.isEmpty())
        return {0, 0, 0};
    if (palette.size() == 1)
        return palette.first();
    const double scaled = wrap01(t) * double(palette.size());
    const int i0 = static_cast<int>(std::floor(scaled)) % palette.size();
    const int i1 = (i0 + 1) % palette.size();
    const double frac = scaled - std::floor(scaled);
    return blendRgb(palette[i0], palette[i1], frac);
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

    const QVector<RgbColor> pal = effectivePalette(params);
    const double seedOffset = double(params.deviceSeed % 17u) * 0.173;
    const double denom = static_cast<double>(std::max(1, ledCount));

    switch (params.effect) {
    case EffectId::Off:
        out.fill({0, 0, 0});
        break;

    case EffectId::ThemeSync:
        out.fill(params.themeAccent.scaled(bright));
        break;

    case EffectId::ThemeSymphony:
        for (int i = 0; i < ledCount; ++i) {
            const double pos = double(i) / denom - phaseCycles * 0.25 + seedOffset;
            out[i] = samplePalette(pal, pos).scaled(bright);
        }
        break;

    case EffectId::Static:
        out.fill(params.primary.scaled(bright));
        break;

    case EffectId::Breathing: {
        // Start at peak brightness on pal[0] at phase 0; switch smoothly to the next palette color at each dark trough.
        const double halfCycles = phaseCycles * 0.5;
        const double wave = 0.5 + 0.5 * std::cos(halfCycles * 2.0 * M_PI);
        const int breathIndex = static_cast<int>(std::floor(halfCycles + 0.5));
        const int colorIdx = ((breathIndex % pal.size()) + pal.size()) % pal.size();
        const RgbColor c = blendRgb({0, 0, 0}, pal[colorIdx], wave).scaled(bright);
        out.fill(c);
        break;
    }

    case EffectId::GradientWave: {
        for (int i = 0; i < ledCount; ++i) {
            const double t = double(i) / denom - phaseCycles * 0.30 + seedOffset * 0.5;
            out[i] = samplePalette(pal, t).scaled(bright);
        }
        break;
    }

    case EffectId::Comet: {
        const double travel = phaseCycles * 0.55 + seedOffset;
        const double head = wrap01(travel) * denom;
        const double tailLen = std::max(3.5, denom * 0.42);
        const int pass = static_cast<int>(std::floor(travel));
        const int hIdx = ((pass % pal.size()) + pal.size()) % pal.size();
        const int tIdx = (hIdx + 1) % pal.size();
        const RgbColor headColor = pal[hIdx];
        const RgbColor tailColor = pal[tIdx];
        const RgbColor ambient = blendRgb({0, 0, 0}, tailColor, 0.10);

        for (int i = 0; i < ledCount; ++i) {
            double dist = head - double(i);
            if (dist < 0.0)
                dist += denom;
            const double intensity = std::exp(-dist / (tailLen * 0.38));
            const RgbColor cometC = blendRgb(tailColor, headColor, std::pow(intensity, 0.65));
            const RgbColor finalC = blendRgb(ambient, cometC, intensity);
            out[i] = finalC.scaled(bright);
        }
        break;
    }

    case EffectId::Rain: {
        const int dropCount = std::clamp(ledCount / 6 + 2, 2, 6);
        const RgbColor backdrop = blendRgb({0, 0, 0}, pal.first(), 0.06);
        for (int i = 0; i < ledCount; ++i) {
            double best = 0.0;
            RgbColor bestColor = pal.first();
            for (int d = 0; d < dropCount; ++d) {
                const uint32_t dropId = static_cast<uint32_t>(d) + params.deviceSeed * 13u;
                const double speedMul = 0.75 + hashUnit(dropId, 11u) * 0.55;
                const double offset = hashUnit(dropId, 29u);
                const double pos = wrap01(phaseCycles * 0.65 * speedMul + offset) * (denom + 3.0);
                const double dist = pos - double(i);
                if (dist >= 0.0 && dist < 4.5) {
                    const double intensity = std::exp(-dist * 0.95);
                    if (intensity > best) {
                        best = intensity;
                        const int cycleIdx = static_cast<int>(std::floor(phaseCycles * 0.65 * speedMul + offset));
                        const int colorIdx = static_cast<int>(hashU32(dropId ^ static_cast<uint32_t>(cycleIdx) * 71u) % static_cast<uint32_t>(pal.size()));
                        bestColor = pal[colorIdx];
                    }
                }
            }
            out[i] = blendRgb(backdrop, bestColor, best).scaled(bright);
        }
        break;
    }

    case EffectId::StarryNight: {
        const RgbColor nightBase = blendRgb({0, 0, 0}, pal.first(), 0.08);
        for (int i = 0; i < ledCount; ++i) {
            const uint32_t starId = static_cast<uint32_t>(i) * 31u + params.deviceSeed * 97u;
            const double rate = 0.35 + hashUnit(starId, 3u) * 0.65;
            const double offset = hashUnit(starId, 7u);
            const double local = wrap01(phaseCycles * rate + offset);
            const double pulse = std::pow(std::max(0.0, std::sin(local * M_PI)), 6.0);
            const int twinkleEpoch = static_cast<int>(std::floor(phaseCycles * rate + offset));
            const int colorIdx = static_cast<int>(hashU32(starId ^ static_cast<uint32_t>(twinkleEpoch) * 19u) % static_cast<uint32_t>(pal.size()));
            out[i] = blendRgb(nightBase, pal[colorIdx], pulse).scaled(bright);
        }
        break;
    }

    case EffectId::Aurora: {
        for (int i = 0; i < ledCount; ++i) {
            const double x = double(i) / denom;
            const double wave1 = 0.5 + 0.5 * std::sin((x * 2.0 - phaseCycles * 0.28 + seedOffset) * 2.0 * M_PI);
            const double wave2 = 0.5 + 0.5 * std::sin((x * 3.0 + phaseCycles * 0.19 - seedOffset * 0.7) * 2.0 * M_PI);
            const double mix = 0.55 * wave1 + 0.45 * wave2;
            const double intensity = 0.35 + 0.65 * (0.5 + 0.5 * std::cos((x * 1.5 - phaseCycles * 0.22) * 2.0 * M_PI));
            const RgbColor c = samplePalette(pal, mix * 0.85 + phaseCycles * 0.05);
            out[i] = blendRgb({0, 0, 0}, c, intensity).scaled(bright);
        }
        break;
    }

    case EffectId::Visor: {
        const double sweepPhase = phaseCycles * 0.70 + seedOffset * 0.3;
        const double sweep = 0.5 - 0.5 * std::cos(sweepPhase * 2.0 * M_PI);
        const double head = sweep * std::max(1.0, denom - 1.0);
        const double width = std::max(1.8, denom * 0.16);
        const int bounce = static_cast<int>(std::floor(sweepPhase * 2.0));
        const int coreIdx = ((bounce % pal.size()) + pal.size()) % pal.size();
        const int trailIdx = (coreIdx + 1) % pal.size();
        const RgbColor baseBg = blendRgb({0, 0, 0}, pal[trailIdx], 0.06);
        for (int i = 0; i < ledCount; ++i) {
            const double dist = std::fabs(double(i) - head);
            const double intensity = std::exp(-(dist * dist) / (2.0 * width * width));
            const RgbColor beamColor = blendRgb(pal[trailIdx], pal[coreIdx], intensity);
            out[i] = blendRgb(baseBg, beamColor, intensity).scaled(bright);
        }
        break;
    }

    case EffectId::Marquee: {
        const int spacing = std::max(3, ledCount >= 20 ? 5 : 3);
        const double shift = phaseCycles * double(spacing) * 1.2 + seedOffset * double(spacing);
        for (int i = 0; i < ledCount; ++i) {
            const double pos = std::fmod(double(i) - shift, double(spacing));
            const double norm = (pos < 0.0 ? pos + double(spacing) : pos) / double(spacing);
            const double lit = norm < 0.45 ? 1.0 : std::max(0.08, 1.0 - (norm - 0.45) * 3.0);
            const RgbColor c = samplePalette(pal, double(i) / denom + phaseCycles * 0.12);
            out[i] = blendRgb({0, 0, 0}, c, lit).scaled(bright);
        }
        break;
    }

    case EffectId::Plasma: {
        for (int i = 0; i < ledCount; ++i) {
            const double x = double(i) / denom;
            const double v1 = std::sin((x * 2.5 + phaseCycles * 0.35 + seedOffset) * 2.0 * M_PI);
            const double v2 = std::sin((x * 1.2 - phaseCycles * 0.25) * 2.0 * M_PI);
            const double v3 = std::sin((x * 4.0 + phaseCycles * 0.18 + v1 * 0.3) * 2.0 * M_PI);
            const double t = 0.5 + (v1 + v2 + v3) / 6.0;
            out[i] = samplePalette(pal, t + phaseCycles * 0.08).scaled(bright);
        }
        break;
    }

    case EffectId::RainbowWave: {
        const double v = bright / 100.0;
        for (int i = 0; i < ledCount; ++i) {
            const double hue = double(i) / denom - phaseCycles * 0.35;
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
        const RgbColor c = samplePalette(pal, phaseCycles * 0.22);
        out.fill(c.scaled(bright));
        break;
    }

    case EffectId::Runway: {
        const double shift = phaseCycles * 0.60;
        for (int i = 0; i < ledCount; ++i) {
            const double pos = double(i) / denom - shift;
            if (pal.size() <= 2) {
                const double t = 0.5 + 0.5 * std::sin(pos * 2.0 * M_PI);
                out[i] = blendRgb(pal.first(), pal.last(), t).scaled(bright);
            } else {
                out[i] = samplePalette(pal, pos).scaled(bright);
            }
        }
        break;
    }
    }

    return out;
}

QVector<RgbColor> renderEffectFrame(int ledCount, double timeSec, const EffectParams &params) {
    return renderEffectPhase(ledCount, timeSec * effectSpeedRate(params.speed), params);
}
