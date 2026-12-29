#include "driver_corsair_dram.h"

#include <algorithm>
#include <vector>

namespace {

constexpr int kDefaultLedCount = 10;

// CRC-8/SMBUS (polynomial 0x07, initial value 0x00) used by Corsair DRAM MCU.
uint8_t corsairCrc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

// Safely verifies that an SMBus address hosts a Corsair Vengeance Pro / DRAM RGB MCU
// by reading its 32-byte info block and confirming the CRC-8 stored at register 0x42.
bool probeCorsairDram(SmbusPort &port, uint8_t addr, QString &fwOut) {
    if (!port.writeByteData(addr, 0x61, 0x00))
        return false;
    if (!port.writeByteData(addr, 0x21, 0x00))
        return false;

    uint8_t info[32] {};
    for (int i = 0; i < 32; ++i) {
        const int b = port.readByteData(addr, 0x40);
        if (b < 0)
            return false;
        info[i] = static_cast<uint8_t>(b);
    }

    const int expectedCrc = port.readByteData(addr, 0x42);
    if (expectedCrc < 0)
        return false;

    if (corsairCrc8(info, sizeof(info)) != static_cast<uint8_t>(expectedCrc))
        return false;

    // Bytes 8..11 hold major.minor.build firmware fields on Vengeance Pro DDR4.
    fwOut = QStringLiteral("%1.%2.%3")
                .arg(info[8])
                .arg(info[9])
                .arg(static_cast<uint16_t>(info[10]) | (static_cast<uint16_t>(info[11]) << 8));
    return true;
}

bool isSystemSmbus(const I2cAdapterEntry &bus) {
    // Only probe primary motherboard SMBus controllers (AMD PIIX4 port 0 or Intel I801).
    if (bus.name.contains("PIIX4", Qt::CaseInsensitive) && bus.name.contains("port 0", Qt::CaseInsensitive))
        return true;
    if (bus.name.contains("I801", Qt::CaseInsensitive))
        return true;
    return false;
}

} // namespace

CorsairDramDevice::CorsairDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool CorsairDramDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const int count = m_info.totalLeds();
    if (count <= 0)
        return true;

    if (!m_directInitialized) {
        // Ensure software direct mode is active on the DIMM controller.
        m_port.writeByteData(m_addr, 0x20, 0x00);
        m_directInitialized = true;
    }

    // Direct frame layout: [ledCount, R0, G0, B0, ..., Rn-1, Gn-1, Bn-1, crc8].
    std::vector<uint8_t> buf(static_cast<size_t>(count * 3 + 2), 0);
    buf[0] = static_cast<uint8_t>(count);
    for (int i = 0; i < count; ++i) {
        const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
        buf[static_cast<size_t>(1 + i * 3 + 0)] = c.r;
        buf[static_cast<size_t>(1 + i * 3 + 1)] = c.g;
        buf[static_cast<size_t>(1 + i * 3 + 2)] = c.b;
    }
    buf.back() = corsairCrc8(buf.data(), buf.size() - 1);

    // Send first up to 32 bytes at command 0x31, and any overflow at command 0x32.
    const uint8_t firstLen = static_cast<uint8_t>(std::min<size_t>(32, buf.size()));
    bool ok = m_port.writeI2cBlockData(m_addr, 0x31, buf.data(), firstLen);
    if (ok && buf.size() > 32) {
        const uint8_t restLen = static_cast<uint8_t>(std::min<size_t>(32, buf.size() - 32));
        ok = m_port.writeI2cBlockData(m_addr, 0x32, buf.data() + 32, restLen);
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanCorsairDramDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                            std::vector<std::unique_ptr<RgbDevice>> &devices,
                            QVector<HardwareDiagnostic> &diagnostics) {
    bool foundAnyBus = false;
    for (const auto &bus : i2cAdapters) {
        if (!isSystemSmbus(bus))
            continue;
        foundAnyBus = true;

        if (!bus.accessible) {
            diagnostics.append({
                QStringLiteral("error"),
                QStringLiteral("DRAM SMBus (%1)").arg(bus.devPath),
                QStringLiteral("Permission denied on %1 (%2)").arg(bus.devPath, bus.name),
                QStringLiteral("Grant i2c group/udev access to /dev/i2c-* so RGB RAM modules can be controlled."),
            });
            continue;
        }

        int slotIndex = 0;
        for (uint8_t addr = 0x58; addr <= 0x5F; ++addr) {
            SmbusPort port;
            if (!port.open(bus.devPath))
                break;

            QString fw;
            if (!probeCorsairDram(port, addr, fw))
                continue;

            ++slotIndex;
            RgbDeviceInfo info;
            info.id = QStringLiteral("corsair_dram:0x%1").arg(addr, 2, 16, QChar('0'));
            info.name = QStringLiteral("Corsair Vengeance RGB Pro #%1").arg(slotIndex);
            info.vendor = QStringLiteral("Corsair");
            info.driver = QStringLiteral("corsair_dram");
            info.category = DeviceCategory::Memory;
            info.transport = QStringLiteral("I2C SMBus");
            info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
            info.firmware = fw;
            info.zones.append({
                QStringLiteral("dimm"),
                QStringLiteral("DIMM Bar"),
                kDefaultLedCount,
                kDefaultLedCount,
                kDefaultLedCount,
                false,
            });

            devices.push_back(std::make_unique<CorsairDramDevice>(std::move(port), addr, std::move(info)));
        }
    }

    if (!foundAnyBus && i2cAdapters.isEmpty()) {
        diagnostics.append({
            QStringLiteral("info"),
            QStringLiteral("I2C / SMBus"),
            QStringLiteral("No /dev/i2c-* adapters detected."),
            QStringLiteral("Load i2c-dev and your chipset SMBus module (i2c-piix4 or i2c-i801) if you have RGB RAM or GPU."),
        });
    }
}
