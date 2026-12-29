#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QVector>
#include <array>
#include <memory>
#include <vector>

// Native Linux HID feature-report driver for Razer Chroma devices (VID 0x1532):
// Razer Chroma ARGB Controller, O11 Dynamic Razer Edition, and Razer Chroma peripherals.
class RazerChromaDevice : public RgbDevice {
public:
    enum class Protocol {
        ExtendedMatrix,     // 0x0F:0x02 / 0x0F:0x03 (modern Razer keyboards, mice, mats, headsets)
        ExtendedArgbHub,    // 0x0F:0x03 per-channel 6-port Razer Chroma ARGB Controller (0x0F1F)
        StandardMatrix,     // 0x03:0x0A / 0x03:0x0B legacy Razer Chroma devices
    };

    RazerChromaDevice(HidDevice hid, RgbDeviceInfo info, uint8_t transactionId,
                      uint8_t ledId, Protocol protocol);
    ~RazerChromaDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

    // Builds a 91-byte Razer HID feature report (report ID 0x00 + 90-byte Razer payload with XOR CRC).
    static std::array<uint8_t, 91> buildReport(uint8_t transactionId, uint8_t cmdClass,
                                               uint8_t cmdId, uint8_t dataSize,
                                               const uint8_t *args = nullptr);

private:
    bool sendReport(uint8_t cmdClass, uint8_t cmdId, uint8_t dataSize, const uint8_t *args);

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    uint8_t m_txId = 0x1F;
    uint8_t m_ledId = 0x00;
    Protocol m_protocol = Protocol::ExtendedMatrix;
    bool m_customModeActive = false;
};

void scanRazerDevices(const QVector<HidDeviceEntry> &hidEntries,
                      std::vector<std::unique_ptr<RgbDevice>> &devices,
                      QVector<HardwareDiagnostic> &diagnostics);
