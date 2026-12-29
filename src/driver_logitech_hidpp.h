#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID++ 2.0 driver for Logitech G LIGHTSYNC peripherals (VID 0x046D).
// Dynamically discovers feature 0x8070 (colorLedEffects) or 0x8071 (rgbEffects) via IRoot (0x0000),
// enabling automatic support across dozens of Logitech G mice, keyboards, headsets, and speakers.
class LogitechHidppDevice : public RgbDevice {
public:
    LogitechHidppDevice(HidDevice hid, RgbDeviceInfo info, uint8_t devIndex,
                        uint8_t featureIndex, uint16_t featureId, int zoneCount);
    ~LogitechHidppDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool enableSoftwareControl();

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    uint8_t m_devIndex = 0xFF;
    uint8_t m_featureIndex = 0;
    uint16_t m_featureId = 0x8070;
    int m_zoneCount = 1;
    bool m_directInitialized = false;
};

void scanLogitechHidppDevices(const QVector<HidDeviceEntry> &hidEntries,
                              std::vector<std::unique_ptr<RgbDevice>> &devices,
                              QVector<HardwareDiagnostic> &diagnostics);
