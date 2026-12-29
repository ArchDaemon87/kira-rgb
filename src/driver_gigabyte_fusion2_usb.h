#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID feature-report driver for Gigabyte / AORUS RGB Fusion 2.0 USB motherboards
// (ITE IT8297 / IT5702 / IT5711 controllers on VID 0x048D).
class GigabyteFusion2UsbDevice : public RgbDevice {
public:
    GigabyteFusion2UsbDevice(HidDevice hid, RgbDeviceInfo info, uint16_t productId);
    ~GigabyteFusion2UsbDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool sendCcReport(uint8_t a, uint8_t b, uint8_t c = 0x00);
    bool setSingleZoneColor(int zoneIdx, RgbColor c);
    bool setArgbStripColors(uint8_t stripHeader, const RgbColor *colors, int count);
    bool applyEffects();

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    uint16_t m_productId = 0;
    bool m_initialized = false;
};

void scanGigabyteFusion2UsbDevices(const QVector<HidDeviceEntry> &hidEntries,
                                   std::vector<std::unique_ptr<RgbDevice>> &devices,
                                   QVector<HardwareDiagnostic> &diagnostics);
