#pragma once

#include "rgb_driver.h"
#include "smbus_transport.h"

#include <QVector>
#include <memory>
#include <vector>

// Native Linux SMBus driver for Crucial Ballistix RGB (Micron) DRAM modules.
class CrucialBallistixDramDevice : public RgbDevice {
public:
    CrucialBallistixDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info);
    ~CrucialBallistixDramDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool writeRegisterBlock(uint16_t reg, const uint8_t *data, uint8_t len);

    SmbusPort m_port;
    uint8_t m_addr = 0;
    RgbDeviceInfo m_info;
};

// Native Linux SMBus driver for Kingston Fury Beast / Renegade DDR4 & DDR5 RGB DRAM.
class KingstonFuryDramDevice : public RgbDevice {
public:
    KingstonFuryDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info);
    ~KingstonFuryDramDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    SmbusPort m_port;
    uint8_t m_addr = 0;
    RgbDeviceInfo m_info;
    bool m_directInitialized = false;
};

void scanExtraDramDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                          std::vector<std::unique_ptr<RgbDevice>> &devices,
                          QVector<HardwareDiagnostic> &diagnostics);
