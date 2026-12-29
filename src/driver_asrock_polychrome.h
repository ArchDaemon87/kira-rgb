#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID driver for ASRock Polychrome USB motherboards (0x26CE:0x01A2).
class AsrockPolychromeUsbDevice : public RgbDevice {
public:
    AsrockPolychromeUsbDevice(HidDevice hid, RgbDeviceInfo info, QVector<bool> rgSwap);
    ~AsrockPolychromeUsbDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    HidDevice m_hid;
    RgbDeviceInfo m_info;
    QVector<bool> m_rgSwap;
    bool m_rgSwapCleared = false;
};

void scanAsrockPolychromeDevices(const QVector<HidDeviceEntry> &hidEntries,
                                 std::vector<std::unique_ptr<RgbDevice>> &devices,
                                 QVector<HardwareDiagnostic> &diagnostics);
