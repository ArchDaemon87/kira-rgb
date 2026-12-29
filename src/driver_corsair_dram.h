#pragma once

#include "rgb_driver.h"
#include "smbus_transport.h"

#include <QVector>
#include <memory>
#include <vector>

class CorsairDramDevice : public RgbDevice {
public:
    CorsairDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info);
    ~CorsairDramDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    SmbusPort m_port;
    uint8_t m_addr = 0;
    RgbDeviceInfo m_info;
    bool m_directInitialized = false;
};

// Scans Corsair Vengeance RGB Pro / Dominator DDR4 modules over SMBus (0x58-0x5F).
void scanCorsairDramDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                            std::vector<std::unique_ptr<RgbDevice>> &devices,
                            QVector<HardwareDiagnostic> &diagnostics);
