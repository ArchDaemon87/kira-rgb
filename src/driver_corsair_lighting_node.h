#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QElapsedTimer>
#include <QVector>
#include <memory>
#include <vector>

// Native Linux HID driver for Corsair Lighting Node Pro, Lighting Node Core,
// Commander Pro, LS100, LT100, and Spec Omega RGB controllers (VID 0x1B1C).
class CorsairLightingNodeDevice : public RgbDevice {
public:
    CorsairLightingNodeDevice(HidDevice hid, RgbDeviceInfo info, int channelCount);
    ~CorsairLightingNodeDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;
    void keepAlive() override;

private:
    bool writeAndRead(const uint8_t *outBuf, uint8_t *inBuf = nullptr);
    bool sendPortState(uint8_t channel, uint8_t state);
    bool sendDirectChunk(uint8_t channel, uint8_t start, uint8_t count, uint8_t colorCh, const uint8_t *data);
    bool sendCommit();

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    int m_channelCount = 2;
    QElapsedTimer m_lastCommitTimer;
};

void scanCorsairLightingNodeDevices(const QVector<HidDeviceEntry> &hidEntries,
                                    std::vector<std::unique_ptr<RgbDevice>> &devices,
                                    QVector<HardwareDiagnostic> &diagnostics);
