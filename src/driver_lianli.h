#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

class LianLiUniHubDevice : public RgbDevice {
public:
    LianLiUniHubDevice(HidDevice hid, RgbDeviceInfo info, uint16_t productId);
    ~LianLiUniHubDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;
    bool resizeZone(int zoneIndex, int newCount) override;

private:
    bool configureChannels();
    bool sendChannelFanCount(int channel, int fanCount);
    bool sendUnmergedMode();
    bool sendChannelColors(int channel, const QVector<RgbColor> &fanColors);
    bool sendChannelStaticMode(int channel);

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    uint16_t m_productId = 0;
    bool m_channelsConfigured = false;
};

// Scans connected Lian Li Uni Hub USB HID controllers (SL / AL / SL-Infinity / SL V2 / AL V2).
void scanLianLiDevices(const QVector<HidDeviceEntry> &hidEntries,
                       std::vector<std::unique_ptr<RgbDevice>> &devices,
                       QVector<HardwareDiagnostic> &diagnostics);
