#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

class AsusAuraMainboardDevice : public RgbDevice {
public:
    AsusAuraMainboardDevice(HidDevice hid, RgbDeviceInfo info, bool hasFixedZone, int argbHeaderCount);
    ~AsusAuraMainboardDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool enableDirectMode();
    bool sendDirectChannel(uint8_t channelId, const RgbColor *colors, int count);

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    bool m_hasFixedZone = true;
    int m_argbHeaderCount = 0;
    bool m_directEnabled = false;
};

// Scans ASUS Aura USB motherboard RGB controllers (0b05:18f3, 19af, 1939).
void scanAsusAuraDevices(const QVector<HidDeviceEntry> &hidEntries,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics);
