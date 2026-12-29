#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID driver for AMD Wraith Prism CPU cooler (0x2516:0x0051).
class AmdWraithPrismDevice : public RgbDevice {
public:
    AmdWraithPrismDevice(HidDevice hid, RgbDeviceInfo info);
    ~AmdWraithPrismDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool sendChannelColor(uint8_t channel, RgbColor c);

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    bool m_directRemapped = false;
};

// Native Linux HID driver for Cooler Master ARGB Controller (0x2516:0x1011).
class CoolerMasterArgbDevice : public RgbDevice {
public:
    CoolerMasterArgbDevice(HidDevice hid, RgbDeviceInfo info);
    ~CoolerMasterArgbDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    HidDevice m_hid;
    RgbDeviceInfo m_info;
};

// Native Linux HID driver for SteelSeries Rival gaming mice (VID 0x1038).
class SteelSeriesRivalDevice : public RgbDevice {
public:
    enum class Variant { Rival100, Rival300, Rival600 };

    SteelSeriesRivalDevice(HidDevice hid, RgbDeviceInfo info, Variant variant);
    ~SteelSeriesRivalDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    HidDevice m_hid;
    RgbDeviceInfo m_info;
    Variant m_variant = Variant::Rival100;
};

// Native Linux Raw HID driver for QMK OpenRGB keyboards (Usage Page 0xFF60, Usage 0x61).
class QmkOpenRgbDevice : public RgbDevice {
public:
    QmkOpenRgbDevice(HidDevice hid, RgbDeviceInfo info, int packetSize);
    ~QmkOpenRgbDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    HidDevice m_hid;
    RgbDeviceInfo m_info;
    int m_packetSize = 32;
    bool m_directModeEnabled = false;
};

// Scans AMD Wraith Prism, Cooler Master ARGB, SteelSeries Rival, and QMK OpenRGB keyboards.
void scanExtraPeripheralDevices(const QVector<HidDeviceEntry> &hidEntries,
                                std::vector<std::unique_ptr<RgbDevice>> &devices,
                                QVector<HardwareDiagnostic> &diagnostics);
