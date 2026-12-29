#include "driver_corsair_dram.h"

#include <QThread>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {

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

struct CorsairDramModel {
    uint16_t modelId;
    const char *name;
    int ledCount;
    bool reverseLeds;
};

constexpr CorsairDramModel kDramModels[] = {
    {0x0100, "Corsair Vengeance RGB Pro", 10, false},
    {0x0101, "Corsair Vengeance RGB Pro", 10, false},
    {0x0200, "Corsair Dominator Platinum RGB", 12, true},
    {0x0201, "Corsair Dominator Platinum RGB", 12, true},
    {0x0300, "Corsair Vengeance RGB Pro SL", 10, false},
    {0x0301, "Corsair Vengeance RGB Pro SL", 10, false},
    {0x0400, "Corsair Vengeance RGB", 6, false},
    {0x0401, "Corsair Vengeance RGB", 6, false},
    {0x0600, "Corsair Dominator Platinum RGB DDR5", 12, true},
    {0x0601, "Corsair Dominator Platinum RGB DDR5", 12, true},
    {0x0700, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0701, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0800, "Corsair Dominator Titanium RGB", 12, true},
    {0x0801, "Corsair Dominator Titanium RGB", 12, true},
    {0x0810, "Corsair Dominator Titanium RGB", 12, true},
    {0x0811, "Corsair Dominator Titanium RGB", 12, true},
    {0x0900, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0901, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0910, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0911, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0A00, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0A01, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0A10, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0A11, "Corsair Vengeance RGB DDR5", 10, false},
    {0x0B00, "Corsair Vengeance RGB DDR5", 6, false},
    {0x0B01, "Corsair Vengeance RGB DDR5", 6, false},
};

struct DramProbeInfo {
    QString modelName;
    QString firmware;
    int ledCount = 10;
    uint8_t protocolVersion = 4;
    bool reverseLeds = false;
};

// Safely verifies that an SMBus address hosts a Corsair DRAM RGB MCU:
// 1. Read-only signature check on registers 0x43 and 0x44 before issuing any writes.
// 2. Read 32-byte info block from 0x40 and verify its CRC-8 against register 0x42.
bool probeCorsairDram(SmbusPort &port, uint8_t addr, DramProbeInfo &out) {
    const int r43 = port.readByteData(addr, 0x43);
    if (r43 != 0x1A && r43 != 0x1B && r43 != 0x1C)
        return false;
    const int r44 = port.readByteData(addr, 0x44);
    if (r44 != 0x01 && r44 != 0x03 && r44 != 0x04)
        return false;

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

    const uint16_t modelId = static_cast<uint16_t>(info[2]) | (static_cast<uint16_t>(info[3]) << 8);
    out.modelName = QStringLiteral("Corsair Vengeance RGB Pro");
    out.ledCount = 10;
    out.reverseLeds = false;
    for (const auto &m : kDramModels) {
        if (m.modelId == modelId) {
            out.modelName = QString::fromLatin1(m.name);
            out.ledCount = m.ledCount;
            out.reverseLeds = m.reverseLeds;
            break;
        }
    }

    out.protocolVersion = info[28];
    const uint16_t build = static_cast<uint16_t>(info[10]) | (static_cast<uint16_t>(info[11]) << 8);
    out.firmware = QStringLiteral("%1.%2.%3").arg(info[9]).arg(info[8]).arg(build);
    return true;
}

bool isSystemSmbus(const I2cAdapterEntry &bus) {
    if (bus.name.contains("PIIX4", Qt::CaseInsensitive) && bus.name.contains("port 0", Qt::CaseInsensitive))
        return true;
    if (bus.name.contains("I801", Qt::CaseInsensitive))
        return true;
    return false;
}

} // namespace

CorsairDramDevice::CorsairDramDevice(SmbusPort port, uint8_t address, uint8_t protocolVersion,
                                     bool reverseLeds, RgbDeviceInfo info)
    : m_port(std::move(port))
    , m_addr(address)
    , m_protocolVersion(protocolVersion)
    , m_reverseLeds(reverseLeds)
    , m_info(std::move(info)) {}

bool CorsairDramDevice::waitForReady() {
    for (int i = 0; i < 5; ++i) {
        const int st = m_port.readByteData(m_addr, 0x30);
        if (st >= 0 && (st & 0x08) == 0)
            return true;
        QThread::msleep(10);
    }
    return false;
}

bool CorsairDramDevice::sendDirectBlock(const uint8_t *buf, size_t len) {
    // Corsair MCU wire protocol requires SMBus Block Write (I2C_SMBUS_BLOCK_DATA),
    // which includes the byte-count byte on the wire (and is supported by i2c-piix4).
    uint8_t firstBlock[32] {};
    const size_t firstCopy = std::min<size_t>(32, len);
    std::memcpy(firstBlock, buf, firstCopy);
    if (!m_port.writeBlockData(m_addr, 0x31, firstBlock, 32))
        return false;
    if (len > 32) {
        const uint8_t restLen = static_cast<uint8_t>(std::min<size_t>(32, len - 32));
        if (!m_port.writeBlockData(m_addr, 0x32, buf + 32, restLen))
            return false;
    }
    return true;
}

bool CorsairDramDevice::sendDirectWordFallback(const uint8_t *buf, size_t len) {
    // Word-data packing fallback for SMBus hosts without SMBus Block Write support:
    // packs every 5 bytes [b0..b4] into two SMBus Word writes (0x9x first, 0xAx thereafter).
    size_t i = 0;
    while (i < len) {
        const uint8_t base = (i == 0) ? 0x90 : 0xA0;
        const uint8_t b0 = buf[i];
        if (i + 1 >= len)
            return m_port.writeWordData(m_addr, base, b0);
        const uint8_t b1 = buf[i + 1];
        if (i + 2 >= len)
            return m_port.writeWordData(m_addr, base, static_cast<uint16_t>(b0 | (b1 << 8)));
        const uint8_t b2 = buf[i + 2];
        if (!m_port.writeWordData(m_addr, static_cast<uint8_t>(base | (b2 & 0x0F)),
                                  static_cast<uint16_t>(b0 | (b1 << 8))))
            return false;
        const uint8_t b3 = (i + 3 < len) ? buf[i + 3] : 0;
        const uint8_t b4 = (i + 4 < len) ? buf[i + 4] : 0;
        if (!m_port.writeWordData(m_addr, static_cast<uint8_t>(0xA0 | (b2 >> 4)),
                                  static_cast<uint16_t>(b3 | (b4 << 8))))
            return false;
        i += 5;
    }
    return true;
}

bool CorsairDramDevice::sendLegacyCustom(const QVector<RgbColor> &colors) {
    const int count = m_info.totalLeds();
    if (!m_legacyModeInitialized) {
        uint8_t modeBuf[20] {};
        modeBuf[0] = 0x10; // Custom per-LED mode
        modeBuf[2] = 0x01; // Per-LED color mode
        modeBuf[7] = 0xFF; // Brightness
        modeBuf[11] = 0xFF;
        if (!m_port.writeByteData(m_addr, 0x0B, 0x00) || !m_port.writeByteData(m_addr, 0x21, 0x00))
            return false;
        for (uint8_t b : modeBuf) {
            if (!m_port.writeByteData(m_addr, 0x20, b))
                return false;
        }
        if (m_port.readByteData(m_addr, 0x42) != corsairCrc8(modeBuf, sizeof(modeBuf)))
            return false;
        if (!m_port.writeByteData(m_addr, 0x82, 0x01))
            return false;
        waitForReady();
        QThread::msleep(15);
        m_legacyModeInitialized = true;
    }

    std::vector<uint8_t> buf(static_cast<size_t>(count * 4), 0);
    for (int i = 0; i < count; ++i) {
        const int src = m_reverseLeds ? (count - 1 - i) : i;
        const RgbColor c = (src < colors.size()) ? colors[src] : RgbColor{0, 0, 0};
        buf[static_cast<size_t>(i * 4 + 0)] = c.r;
        buf[static_cast<size_t>(i * 4 + 1)] = c.g;
        buf[static_cast<size_t>(i * 4 + 2)] = c.b;
        buf[static_cast<size_t>(i * 4 + 3)] = 0xFF;
    }

    if (!m_port.writeByteData(m_addr, 0x0B, 0x00) || !m_port.writeByteData(m_addr, 0x21, 0x00))
        return false;
    for (uint8_t b : buf) {
        if (!m_port.writeByteData(m_addr, 0x20, b))
            return false;
    }
    if (m_port.readByteData(m_addr, 0x42) != corsairCrc8(buf.data(), buf.size()))
        return false;
    if (!m_port.writeByteData(m_addr, 0x82, 0x02))
        return false;
    waitForReady();
    return true;
}

bool CorsairDramDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const int count = m_info.totalLeds();
    if (count <= 0)
        return true;

    bool ok = false;
    if (m_protocolVersion <= 3) {
        ok = sendLegacyCustom(colors);
    } else {
        // Protocol v4+: a valid CRC-checked Direct block write to 0x31 activates Direct mode directly.
        std::vector<uint8_t> buf(static_cast<size_t>(count * 3 + 2), 0);
        buf[0] = static_cast<uint8_t>(count);
        for (int i = 0; i < count; ++i) {
            const int src = m_reverseLeds ? (count - 1 - i) : i;
            const RgbColor c = (src < colors.size()) ? colors[src] : RgbColor{0, 0, 0};
            buf[static_cast<size_t>(1 + i * 3 + 0)] = c.r;
            buf[static_cast<size_t>(1 + i * 3 + 1)] = c.g;
            buf[static_cast<size_t>(1 + i * 3 + 2)] = c.b;
        }
        buf.back() = corsairCrc8(buf.data(), buf.size() - 1);

        ok = sendDirectBlock(buf.data(), buf.size());
        if (!ok)
            ok = sendDirectWordFallback(buf.data(), buf.size());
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
        // DDR4 DIMMs live at 0x58..0x5F; DDR5 DIMMs live at 0x18..0x1F.
        static constexpr uint8_t kRanges[2][2] = {{0x58, 0x5F}, {0x18, 0x1F}};
        for (const auto &range : kRanges) {
            for (uint8_t addr = range[0]; addr <= range[1]; ++addr) {
                SmbusPort port;
                if (!port.open(bus.devPath))
                    break;

                DramProbeInfo probe;
                if (!probeCorsairDram(port, addr, probe))
                    continue;

                ++slotIndex;
                RgbDeviceInfo info;
                info.id = QStringLiteral("corsair_dram:0x%1").arg(addr, 2, 16, QChar('0'));
                info.name = QStringLiteral("%1 #%2").arg(probe.modelName).arg(slotIndex);
                info.vendor = QStringLiteral("Corsair");
                info.driver = QStringLiteral("corsair_dram");
                info.category = DeviceCategory::Memory;
                info.transport = QStringLiteral("I2C SMBus");
                info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
                info.firmware = probe.firmware;
                info.zones.append({
                    QStringLiteral("dimm"),
                    QStringLiteral("DIMM Bar"),
                    probe.ledCount,
                    probe.ledCount,
                    probe.ledCount,
                    false,
                });

                devices.push_back(std::make_unique<CorsairDramDevice>(
                    std::move(port), addr, probe.protocolVersion, probe.reverseLeds, std::move(info)));
                QThread::msleep(10);
            }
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
