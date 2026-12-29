#pragma once

#include "rgb_driver.h"

#include <QVector>
#include <memory>
#include <vector>

class SysfsMulticolorLedDevice : public RgbDevice {
public:
    SysfsMulticolorLedDevice(QString sysfsDir, int maxBrightness, QVector<int> channelMap, RgbDeviceInfo info);
    ~SysfsMulticolorLedDevice() override = default;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;

private:
    QString m_sysfsDir;
    int m_maxBrightness = 255;
    QVector<int> m_channelMap; // indices 0=R, 1=G, 2=B in multi_index order
    RgbDeviceInfo m_info;
};

// Scans Linux /sys/class/leds for multicolor RGB LEDs (skipping keyboard lock & NIC indicators).
void scanSysfsLedDevices(std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics);
