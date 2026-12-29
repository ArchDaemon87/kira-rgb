#pragma once

#include "hid_transport.h"
#include "rgb_driver.h"

#include <QElapsedTimer>
#include <QVector>
#include <memory>
#include <vector>

class CorsairCommanderCoreDevice : public RgbDevice {
public:
    CorsairCommanderCoreDevice(HidDevice hid, RgbDeviceInfo info, bool hasPump, bool isXt, size_t reportLen);
    ~CorsairCommanderCoreDevice() override;

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override;
    void keepAlive() override;

private:
    bool sendCommand(const uint8_t *cmd, size_t cmdLen,
                     const uint8_t *payload = nullptr, size_t payloadLen = 0,
                     QByteArray *responseOut = nullptr);
    bool initController();
    bool enterSoftwareMode();
    bool writeEndpoint(uint8_t endpoint, const uint8_t dataType[2], const uint8_t *data, size_t len);
    bool readEndpoint(uint8_t endpoint, QByteArray &out);
    void detectZones();

    HidDevice m_hid;
    RgbDeviceInfo m_info;
    bool m_hasPump = true;
    bool m_isXt = false;
    size_t m_reportLen = 96;
    bool m_controllerInitialized = false;
    bool m_inSoftwareMode = false;
    QVector<RgbColor> m_lastColors;
    QElapsedTimer m_lastWriteTimer;
};

// Scans Corsair Commander Core / Core XT / ST USB HID controllers.
void scanCorsairCommanderDevices(const QVector<HidDeviceEntry> &hidEntries,
                                 std::vector<std::unique_ptr<RgbDevice>> &devices,
                                 QVector<HardwareDiagnostic> &diagnostics);
