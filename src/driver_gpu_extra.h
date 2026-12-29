#pragma once

#include "rgb_driver.h"
#include "smbus_transport.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux I2C/SMBus driver for Gigabyte / AORUS RGB Fusion 2.0 GPUs (subvendor 0x1458).
class GigabyteFusion2GpuDevice : public RgbDevice {
public:
    GigabyteFusion2GpuDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info);
    ~GigabyteFusion2GpuDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    SmbusPort m_port;
    uint8_t m_addr = 0;
    RgbDeviceInfo m_info;
};

// Native Linux I2C/SMBus driver for Sapphire Nitro+ Glow V3 AMD GPUs (subvendor 0x1DA2 @ 0x55).
class SapphireNitroGpuDevice : public RgbDevice {
public:
    SapphireNitroGpuDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info);
    ~SapphireNitroGpuDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    SmbusPort m_port;
    uint8_t m_addr = 0x55;
    RgbDeviceInfo m_info;
    bool m_modeInitialized = false;
};

// Scans Gigabyte RGB Fusion 2.0 and Sapphire Nitro+ V3 SMBus GPUs (strictly PCI subvendor-gated).
void scanExtraGpuDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics);
