#pragma once

#include "rgb_driver.h"
#include "smbus_transport.h"

#include <QVector>
#include <memory>
#include <vector>

class CorsairDramDevice : public RgbDevice {
public:
    CorsairDramDevice(SmbusPort port, uint8_t address, uint8_t protocolVersion, bool reverseLeds, RgbDeviceInfo info);
    ~CorsairDramDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    bool sendDirectBlock(const uint8_t *buf, size_t len);
    bool sendDirectWordFallback(const uint8_t *buf, size_t len);
    bool sendLegacyCustom(const QVector<RgbColor> &colors);
    bool waitForReady();

    SmbusPort m_port;
    uint8_t m_addr = 0;
    uint8_t m_protocolVersion = 4;
    bool m_reverseLeds = false;
    bool m_legacyModeInitialized = false;
    RgbDeviceInfo m_info;
};

// Scans Corsair Vengeance RGB Pro / Dominator DDR4 (0x58-0x5F) & DDR5 (0x18-0x1F) over SMBus.
void scanCorsairDramDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                            std::vector<std::unique_ptr<RgbDevice>> &devices,
                            QVector<HardwareDiagnostic> &diagnostics);
