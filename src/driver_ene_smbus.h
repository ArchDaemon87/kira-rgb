#pragma once

#include "rgb_driver.h"
#include "smbus_transport.h"

#include <QVector>
#include <memory>
#include <vector>

class EneSmbusGpuDevice : public RgbDevice {
public:
    EneSmbusGpuDevice(SmbusPort port, uint8_t address, uint16_t directReg, RgbDeviceInfo info);
    ~EneSmbusGpuDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool writeRegisterByte(uint16_t reg, uint8_t value);
    bool writeRegisterBlock(uint16_t reg, const uint8_t *data, size_t len);

    SmbusPort m_port;
    uint8_t m_addr = 0;
    uint16_t m_directReg = 0x8100;
    RgbDeviceInfo m_info;
    bool m_directInitialized = false;
};

// Scans ASUS/ENE SMBus GPU lighting controllers on AMDGPU OEM I2C buses.
void scanEneSmbusDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics);
