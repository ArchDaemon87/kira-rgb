#include "driver_ene_smbus.h"

#include <algorithm>
#include <vector>

namespace {

constexpr uint16_t kRegDeviceName = 0x1000;
constexpr uint16_t kRegConfigLeds02 = 0x1C02;
constexpr uint16_t kRegConfigLeds03 = 0x1C03;
constexpr uint16_t kRegDirectMode = 0x8020;
constexpr uint16_t kRegMode = 0x8021;
constexpr uint16_t kRegSpeed = 0x8022;
constexpr uint16_t kRegDirection = 0x8023;
constexpr uint16_t kRegApply = 0x80A0;
constexpr uint8_t kCmdSetAddress = 0x00;
constexpr uint8_t kCmdWriteByte = 0x01;
constexpr uint8_t kCmdWriteBlock = 0x03;
constexpr uint8_t kCmdReadByte = 0x81;
// AMDGPU DCN HW I2C engine caps transactions at 16 bytes; OpenRGB chunks ENE SMBus writes to 3 bytes (1 LED).
constexpr size_t kMaxEneBlockBytes = 3;

uint16_t swap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

int readRegisterByte(SmbusPort &port, uint8_t addr, uint16_t reg) {
    if (!port.writeWordData(addr, kCmdSetAddress, swap16(reg)))
        return -1;
    return port.readByteData(addr, kCmdReadByte);
}

QString readEneDeviceName(SmbusPort &port, uint8_t addr) {
    QByteArray raw;
    raw.reserve(16);
    for (uint16_t i = 0; i < 16; ++i) {
        const int b = readRegisterByte(port, addr, static_cast<uint16_t>(kRegDeviceName + i));
        if (b < 0)
            return {};
        if (b == 0)
            break;
        raw.append(static_cast<char>(b));
    }
    return QString::fromLatin1(raw).trimmed();
}

bool usesLegacy0x8000DirectReg(const QString &sig) {
    return sig.startsWith("LED-0116", Qt::CaseInsensitive)
        || sig.startsWith("DIMM_LED-0102", Qt::CaseInsensitive)
        || sig.startsWith("DIMM_LED-0103", Qt::CaseInsensitive)
        || sig.startsWith("AUMA0-E8K4-0101", Qt::CaseInsensitive);
}

bool usesConfigReg1C03(const QString &sig) {
    static const char *const kSuffixes[] = {
        "AUMA0-E6K5-0107", "AUMA0-E6K5-1110", "AUMA0-E6K5-1111",
        "AUMA0-E6K5-1107", "AUMA0-E6K5-0008", "AUMA0-E6K5-1113",
        "AUMA0-E6K5-1114",
    };
    for (const char *s : kSuffixes) {
        if (sig.compare(QLatin1String(s), Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

struct KnownAsusGpu {
    uint16_t pciDevice;
    uint16_t subDevice;
    const char *name;
    int fallbackLedCount;
};

constexpr KnownAsusGpu kKnownGpus[] = {
    {0x73DF, 0x05C7, "ASUS ROG STRIX Radeon RX 6700 XT Gaming OC", 22},
    {0x73BF, 0x05BC, "ASUS ROG STRIX Radeon RX 6800 XT", 22},
    {0x73BF, 0x05BD, "ASUS ROG STRIX Radeon RX 6900 XT", 22},
    {0x73EF, 0x05C8, "ASUS ROG STRIX Radeon RX 6650 XT", 22},
    {0x744C, 0x05EE, "ASUS TUF Gaming Radeon RX 7900 XTX", 14},
    {0x744C, 0x05F0, "ASUS TUF Gaming Radeon RX 7900 XT", 14},
    {0x2204, 0x87B2, "ASUS ROG STRIX GeForce RTX 3090", 22},
    {0x2206, 0x87B0, "ASUS ROG STRIX GeForce RTX 3080", 22},
    {0x2484, 0x87B8, "ASUS ROG STRIX GeForce RTX 3070", 22},
    {0x2684, 0x889C, "ASUS ROG STRIX GeForce RTX 4090", 22},
    {0x2704, 0x889F, "ASUS ROG STRIX GeForce RTX 4080", 22},
};

bool isHostDramSmbus(const I2cAdapterEntry &bus) {
    return bus.name.contains("PIIX4", Qt::CaseInsensitive)
        || bus.name.contains("I801", Qt::CaseInsensitive)
        || bus.name.contains("NCT6775", Qt::CaseInsensitive)
        || bus.name.contains("FCH", Qt::CaseInsensitive);
}

bool testEneDramAddress(SmbusPort &port, uint8_t addr) {
    int probe = port.readByte(addr);
    if (probe < 0)
        probe = port.readByteData(addr, 0x00);
    if (probe < 0)
        return false;

    // ENE SMBus controllers return 0x00..0x0F sequentially across registers 0xA0..0xAF.
    for (int r = 0xA0; r < 0xB0; ++r) {
        if (port.readByteData(addr, static_cast<uint8_t>(r)) != (r - 0xA0))
            return false;
    }

    // Exclude Crucial/Micron Ballistix DIMMs which share the 0xA0..0xAF signature but report "Micron" at 0x1025.
    QByteArray micronBuf;
    micronBuf.reserve(6);
    for (uint16_t i = 0; i < 6; ++i) {
        const int b = readRegisterByte(port, addr, static_cast<uint16_t>(0x1025 + i));
        if (b < 0)
            return false;
        micronBuf.append(static_cast<char>(b));
    }
    return micronBuf != "Micron";
}

} // namespace

EneSmbusGpuDevice::EneSmbusGpuDevice(SmbusPort port, uint8_t address, uint16_t directReg, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_directReg(directReg), m_info(std::move(info)) {}

bool EneSmbusGpuDevice::writeRegisterByte(uint16_t reg, uint8_t value) {
    if (!m_port.writeWordData(m_addr, kCmdSetAddress, swap16(reg)))
        return false;
    return m_port.writeByteData(m_addr, kCmdWriteByte, value);
}

bool EneSmbusGpuDevice::writeRegisterBlock(uint16_t reg, const uint8_t *data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        const uint8_t chunk = static_cast<uint8_t>(std::min(kMaxEneBlockBytes, len - offset));
        if (!m_port.writeWordData(m_addr, kCmdSetAddress, swap16(static_cast<uint16_t>(reg + offset))))
            return false;
        if (!m_port.writeBlockData(m_addr, kCmdWriteBlock, data + offset, chunk)) {
            // Fallback to auto-incrementing byte writes if block write fails on this adapter.
            for (uint8_t i = 0; i < chunk; ++i) {
                if (!m_port.writeByteData(m_addr, kCmdWriteByte, data[offset + i]))
                    return false;
            }
        }
        offset += chunk;
    }
    return true;
}

bool EneSmbusGpuDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const int count = m_info.totalLeds();
    if (count <= 0)
        return true;

    if (!m_directInitialized) {
        // Reset ENE mode/speed/direction control registers before enabling Direct mode (0x8020=0x01,
        // 0x80A0=0x01) so the GPU recovers cleanly even if cold boot or another tool left 0x8021 off/invalid.
        if (!writeRegisterByte(kRegMode, 0x01)
            || !writeRegisterByte(kRegSpeed, 0x00)
            || !writeRegisterByte(kRegDirection, 0x00)
            || !writeRegisterByte(kRegDirectMode, 0x01)
            || !writeRegisterByte(kRegApply, 0x01)) {
            return false;
        }
        m_directInitialized = true;
    }

    // ENE SMBus GPU controllers use R-B-G wire order in their direct color register block.
    std::vector<uint8_t> payload(static_cast<size_t>(count * 3), 0);
    for (int i = 0; i < count; ++i) {
        const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
        payload[static_cast<size_t>(i * 3 + 0)] = c.r;
        payload[static_cast<size_t>(i * 3 + 1)] = c.b;
        payload[static_cast<size_t>(i * 3 + 2)] = c.g;
    }

    // Direct LED writes take effect immediately without sending 0x80A0.
    const bool ok = writeRegisterBlock(m_directReg, payload.data(), payload.size());
    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanEneSmbusDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &bus : i2cAdapters) {
        if (!bus.name.contains("OEM", Qt::CaseInsensitive) || bus.pciSubVendor != 0x1043)
            continue;

        if (!bus.accessible) {
            diagnostics.append({
                QStringLiteral("error"),
                QStringLiteral("ASUS GPU RGB (%1)").arg(bus.devPath),
                QStringLiteral("Permission denied on %1 (%2)").arg(bus.devPath, bus.name),
                QStringLiteral("Add your user to the i2c group or install udev rules for /dev/i2c-*."),
            });
            continue;
        }

        SmbusPort port;
        if (!port.open(bus.devPath))
            continue;

        static constexpr uint8_t kCandidateAddrs[] = {0x67, 0x29};
        for (uint8_t addr : kCandidateAddrs) {
            const QString sig = readEneDeviceName(port, addr);
            if (!sig.startsWith("AUMA", Qt::CaseInsensitive)
                && !sig.startsWith("AUDA", Qt::CaseInsensitive)
                && !sig.startsWith("LED-", Qt::CaseInsensitive))
                continue;

            QString gpuName = QStringLiteral("ASUS ENE SMBus GPU");
            int ledCount = 22;
            for (const auto &known : kKnownGpus) {
                if (known.pciDevice == bus.pciDevice && known.subDevice == bus.pciSubDevice) {
                    gpuName = QString::fromLatin1(known.name);
                    ledCount = known.fallbackLedCount;
                    break;
                }
            }

            // Read actual LED count from ENE hardware config table (0x1C03 or 0x1C02).
            const uint16_t cfgReg = usesConfigReg1C03(sig) ? kRegConfigLeds03 : kRegConfigLeds02;
            const int hwCount = readRegisterByte(port, addr, cfgReg);
            if (hwCount > 0 && hwCount <= 64)
                ledCount = hwCount;

            const uint16_t directReg = usesLegacy0x8000DirectReg(sig) ? 0x8000 : 0x8100;

            RgbDeviceInfo info;
            info.id = QStringLiteral("ene_gpu:%1:%2:0x%3")
                          .arg(bus.pciDevice, 4, 16, QChar('0'))
                          .arg(bus.pciSubDevice, 4, 16, QChar('0'))
                          .arg(addr, 2, 16, QChar('0'));
            info.name = gpuName;
            info.vendor = QStringLiteral("ASUS");
            info.driver = QStringLiteral("ene_smbus");
            info.category = DeviceCategory::Gpu;
            info.transport = QStringLiteral("I2C SMBus");
            info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
            info.firmware = sig;
            info.zones.append({
                QStringLiteral("gpu"),
                QStringLiteral("GPU Shroud"),
                ledCount,
                ledCount,
                ledCount,
                false,
            });

            devices.push_back(std::make_unique<EneSmbusGpuDevice>(std::move(port), addr, directReg, std::move(info)));
            break;
        }
    }

    // Also scan ENE SMBus RGB DRAM (G.Skill Trident Z / Neo / Royal / Z5, TeamGroup, GeIL, Patriot, ASUS Aura DRAM).
    int dramSlotIndex = 0;
    for (const auto &bus : i2cAdapters) {
        if (!isHostDramSmbus(bus) || !bus.accessible)
            continue;

        SmbusPort probePort;
        if (!probePort.open(bus.devPath))
            continue;

        for (uint8_t addr = 0x70; addr <= 0x77; ++addr) {
            if (!testEneDramAddress(probePort, addr))
                continue;
            const QString sig = readEneDeviceName(probePort, addr);
            if (!sig.startsWith("AUDA", Qt::CaseInsensitive)
                && !sig.startsWith("DIMM_LED", Qt::CaseInsensitive)
                && !sig.startsWith("AUMA", Qt::CaseInsensitive)
                && !sig.startsWith("LED-", Qt::CaseInsensitive))
                continue;

            int ledCount = 5;
            const uint16_t cfgReg = usesConfigReg1C03(sig) ? kRegConfigLeds03 : kRegConfigLeds02;
            const int hwCount = readRegisterByte(probePort, addr, cfgReg);
            if (hwCount > 0 && hwCount <= 32)
                ledCount = hwCount;
            const uint16_t directReg = usesLegacy0x8000DirectReg(sig) ? 0x8000 : 0x8100;

            SmbusPort devPort;
            if (!devPort.open(bus.devPath))
                continue;

            ++dramSlotIndex;
            RgbDeviceInfo info;
            info.id = QStringLiteral("ene_dram:%1:0x%2").arg(bus.busNumber).arg(addr, 2, 16, QChar('0'));
            info.name = QStringLiteral("ENE RGB DRAM #%1").arg(dramSlotIndex);
            info.vendor = QStringLiteral("ENE / G.Skill / Aura");
            info.driver = QStringLiteral("ene_smbus_dram");
            info.category = DeviceCategory::Memory;
            info.transport = QStringLiteral("I2C SMBus");
            info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
            info.firmware = sig;
            info.zones.append({
                QStringLiteral("dimm"),
                QStringLiteral("DIMM Bar"),
                ledCount,
                ledCount,
                ledCount,
                false,
            });
            devices.push_back(std::make_unique<EneSmbusGpuDevice>(std::move(devPort), addr, directReg, std::move(info)));
        }
    }
}
