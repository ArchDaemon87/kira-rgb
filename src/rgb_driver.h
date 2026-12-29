#pragma once

#include "rgb_types.h"

#include <QVector>
#include <memory>
#include <vector>

// Abstract interface implemented by every native hardware controller.
class RgbDevice {
public:
    virtual ~RgbDevice() = default;

    virtual RgbDeviceInfo &info() = 0;
    virtual const RgbDeviceInfo &info() const = 0;

    // Writes one frame of RGB values (length == info().totalLeds()) to hardware.
    virtual bool applyColors(const QVector<RgbColor> &colors) = 0;

    // Resizes a resizable zone (e.g. motherboard ARGB header or fan channel).
    virtual bool resizeZone(int zoneIndex, int newCount) {
        auto &zones = info().zones;
        if (zoneIndex < 0 || zoneIndex >= zones.size() || !zones[zoneIndex].resizable)
            return false;
        const int clamped = qBound(zones[zoneIndex].minLeds, newCount, zones[zoneIndex].maxLeds);
        zones[zoneIndex].ledCount = clamped;
        return true;
    }

    // Periodic keepalive for devices with hardware software-mode watchdogs (e.g. Commander Core).
    virtual void keepAlive() {}
};

// Abstract scanner interface so tests can inject deterministic fake hardware.
class HardwareScanner {
public:
    virtual ~HardwareScanner() = default;

    struct ScanResult {
        std::vector<std::unique_ptr<RgbDevice>> devices;
        QVector<HardwareDiagnostic> diagnostics;
    };

    virtual ScanResult scan() = 0;
};
