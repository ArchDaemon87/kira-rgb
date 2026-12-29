#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID driver for NZXT Hue 2, Smart Device V2, RGB & Fan Controller,
// and Kraken X3 / Z3 / 2024 coolers (VID 0x1E71).
class NzxtHue2Device : public RgbDevice {
public:
    NzxtHue2Device(HidDevice hid, RgbDeviceInfo info, int packetSize);
    ~NzxtHue2Device() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool sendDirectChunk(uint8_t channel, uint8_t group, const RgbColor *colors, int count);
    bool sendApply(uint8_t channel);

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    int m_packetSize = 64;
};

void scanNzxtHue2Devices(const QVector<HidDeviceEntry> &hidEntries,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics);
