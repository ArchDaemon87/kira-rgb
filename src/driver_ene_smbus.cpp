#include "driver_ene_smbus.h"

#include <algorithm>

namespace {

constexpr uint16_t kRegDeviceName = 0x1000;
constexpr uint16_t kRegColorsDirect = 0x8000;
constexpr uint16_t kRegDirectMode = 0x8020;
constexpr uint16_t kRegApply = 0x80A0;
constexpr uint8_t kCmdSetAddress = 0x00;
constexpr uint8_t kCmdWriteByte = 0x01;
constexpr uint8_t kCmdWriteBlock = 0x03;
constexpr uint8_t kCmdReadByte = 0x81;

uint16_t swap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

QString readEneDeviceName(SmbusPort &port, uint8_t addr) {
    QByteArray raw;
    raw.reserve(16);
    for (uint16_t i = 0; i < 16; ++i) {
        if (!port.writeWordData(addr, kCmdSetAddress, swap16(static_cast<uint16_t>(kRegDeviceName + i))))
            return {};
        const int b = port.readByteData(addr, kCmdReadByte);
        if (b < 0)
            return {};
        if (b == 0)
            break;
        raw.append(static_cast<char>(b));
    }
    return QString::fromLatin1(raw).trimmed();
}

struct KnownAsusGpu {
    uint16_t pciDevice;
    uint16_t subDevice;
    const char *name;
    int ledCount;
};

constexpr KnownAsusGpu kKnownGpus[] = {
    {0x73DF, 0x05C7, "ASUS ROG STRIX Radeon RX 6700 XT Gaming OC", 22},
    {0x73BF, 0x05BC, "ASUS ROG STRIX Radeon RX 6800 XT", 22},
    {0x73BF, 0x05BD, "ASUS ROG STRIX Radeon RX 6900 XT", 22},
    {0x73EF, 0x05C8, "ASUS ROG STRIX Radeon RX 6650 XT", 22},
};

} // namespace

EneSmbusGpuDevice::EneSmbusGpuDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool EneSmbusGpuDevice::writeRegisterByte(uint16_t reg, uint8_t value) {
    if (!m_port.writeWordData(m_addr, kCmdSetAddress, swap16(reg)))
        return false;
    return m_port.writeByteData(m_addr, kCmdWriteByte, value);
}

bool EneSmbusGpuDevice::writeRegisterBlock(uint16_t reg, const uint8_t *data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        const uint8_t chunk = static_cast<uint8_t>(std::min<size_t>(32, len - offset));
        if (!m_port.writeWordData(m_addr, kCmdSetAddress, swap16(static_cast<uint16_t>(reg + offset))))
            return false;
        if (!m_port.writeBlockData(m_addr, kCmdWriteBlock, data + offset, chunk))
            return false;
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
        // Switch ENE controller into software Direct mode so color registers take effect immediately.
        if (!writeRegisterByte(kRegDirectMode, 0x01))
            return false;
        m_directInitialized = true;
    }

    // ENE SMBus GPU controllers use R-B-G byte order in register block 0x8000.
    std::vector<uint8_t> payload(static_cast<size_t>(count * 3), 0);
    for (int i = 0; i < count; ++i) {
        const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
        payload[static_cast<size_t>(i * 3 + 0)] = c.r;
        payload[static_cast<size_t>(i * 3 + 1)] = c.b;
        payload[static_cast<size_t>(i * 3 + 2)] = c.g;
    }

    bool ok = writeRegisterBlock(kRegColorsDirect, payload.data(), payload.size());
    if (ok)
        ok = writeRegisterByte(kRegApply, 0x01);

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanEneSmbusDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &bus : i2cAdapters) {
        // Only probe ASUS GPU OEM I2C buses to avoid touching display DDC or motherboard buses.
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
                    ledCount = known.ledCount;
                    break;
                }
            }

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

            devices.push_back(std::make_unique<EneSmbusGpuDevice>(std::move(port), addr, std::move(info)));
            break;
        }
    }
}
