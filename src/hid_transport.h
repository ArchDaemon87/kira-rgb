#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <cstdint>

struct HidDeviceEntry {
    QString devPath;          // e.g. "/dev/hidraw8"
    QString sysfsPath;
    uint16_t vendorId = 0;
    uint16_t productId = 0;
    int interfaceNumber = -1;
    uint16_t usagePage = 0;
    uint16_t usage = 0;
    int outputReportBytes = 0; // Parsed from HID report_descriptor (excluding report ID)
    QString name;
    QString serial;
    bool readable = false;
    bool writable = false;
};

// Enumerates Linux /dev/hidraw* nodes via sysfs without requiring libhidapi.
QVector<HidDeviceEntry> enumerateHidDevices();

// Thin RAII wrapper around a Linux hidraw file descriptor.
class HidDevice {
public:
    HidDevice() = default;
    ~HidDevice();

    HidDevice(const HidDevice &) = delete;
    HidDevice &operator=(const HidDevice &) = delete;
    HidDevice(HidDevice &&other) noexcept;
    HidDevice &operator=(HidDevice &&other) noexcept;

    bool open(const QString &devPath);
    void close();
    bool isOpen() const { return m_fd >= 0; }
    QString path() const { return m_path; }

    // Writes an HID output report (including report ID at byte 0, or 0x00 if unnumbered).
    int write(const uint8_t *data, size_t len);
    int write(const QByteArray &data) {
        return write(reinterpret_cast<const uint8_t *>(data.constData()), static_cast<size_t>(data.size()));
    }

    // Sends/receives an HID feature report via Linux HIDIOCSFEATURE / HIDIOCGFEATURE.
    // Byte 0 must be the report ID (or 0x00 if the device uses unnumbered feature reports).
    int sendFeatureReport(const uint8_t *data, size_t len);
    int getFeatureReport(uint8_t *buf, size_t len);

    // Reads an HID input report with timeout in milliseconds. Returns bytes read, 0 on timeout, -1 on error.
    int read(uint8_t *buf, size_t maxLen, int timeoutMs = 200);

    // Drains any stale queued input reports before issuing a request/response exchange.
    void flushInput();

private:
    int m_fd = -1;
    QString m_path;
};
