#pragma once

#include <QString>
#include <QVector>
#include <cstdint>

struct I2cAdapterEntry {
    int busNumber = -1;
    QString devPath;          // e.g. "/dev/i2c-1"
    QString name;             // e.g. "SMBus PIIX4 adapter port 0 at 0b00"
    uint16_t pciVendor = 0;
    uint16_t pciDevice = 0;
    uint16_t pciSubVendor = 0;
    uint16_t pciSubDevice = 0;
    bool accessible = false;
};

// Enumerates Linux /dev/i2c-* buses via sysfs along with their parent PCI IDs.
QVector<I2cAdapterEntry> enumerateI2cAdapters();

// Thin RAII wrapper around a Linux i2c-dev file descriptor using I2C_SMBUS ioctls.
class SmbusPort {
public:
    SmbusPort() = default;
    ~SmbusPort();

    SmbusPort(const SmbusPort &) = delete;
    SmbusPort &operator=(const SmbusPort &) = delete;
    SmbusPort(SmbusPort &&other) noexcept;
    SmbusPort &operator=(SmbusPort &&other) noexcept;

    bool open(const QString &devPath);
    void close();
    bool isOpen() const { return m_fd >= 0; }
    QString path() const { return m_path; }

    bool setSlaveAddress(uint8_t addr);

    // Safe read-only SMBus operations.
    int readByte(uint8_t addr);
    int readByteData(uint8_t addr, uint8_t command);
    int readWordData(uint8_t addr, uint8_t command);
    int readI2cBlockData(uint8_t addr, uint8_t command, uint8_t *outBuf, uint8_t len);

    // SMBus write operations.
    bool writeByte(uint8_t addr, uint8_t value);
    bool writeByteData(uint8_t addr, uint8_t command, uint8_t value);
    bool writeWordData(uint8_t addr, uint8_t command, uint16_t value);
    bool writeBlockData(uint8_t addr, uint8_t command, const uint8_t *data, uint8_t len);
    bool writeI2cBlockData(uint8_t addr, uint8_t command, const uint8_t *data, uint8_t len);
    bool writeRawI2c(uint8_t addr, const uint8_t *data, size_t len);

private:
    int m_fd = -1;
    QString m_path;
    int m_lastAddr = -1;
};
