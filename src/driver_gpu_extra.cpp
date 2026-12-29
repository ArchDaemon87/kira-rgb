#include "driver_gpu_extra.h"

#include <unistd.h>

namespace {

constexpr uint16_t kPciVendorAmd = 0x1002;
constexpr uint16_t kPciVendorNvidia = 0x10DE;
constexpr uint16_t kSubVendorGigabyte = 0x1458;
constexpr uint16_t kSubVendorSapphire = 0x1DA2;

// Sapphire Nitro Glow V3 registers
constexpr uint8_t kSapphireRegExtCtrl = 0x0F;
constexpr uint8_t kSapphireRegMode = 0x10;
constexpr uint8_t kSapphireRegRed = 0x1A;
constexpr uint8_t kSapphireRegGreen = 0x1B;
constexpr uint8_t kSapphireRegBlue = 0x1C;
constexpr uint8_t kSapphireRegBrightness = 0x3E;
constexpr uint8_t kSapphireModeCustom = 0x06;
constexpr uint8_t kSapphireModeOff = 0x07;

// Gigabyte RGB Fusion 2.0 GPU registers
constexpr uint8_t kGigaRegColor = 0x40;
constexpr uint8_t kGigaRegMode = 0x88;
constexpr uint8_t kGigaRegColorLeftMid = 0xB0;
constexpr uint8_t kGigaModeStatic = 0x01;
constexpr uint8_t kGigaMaxBrightness = 0x63;

bool probeGigabyteGpuHandshake(SmbusPort &port, uint8_t addr) {
    static constexpr uint8_t kProbe[8] = {0xAB, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    if (!port.writeRawI2c(addr, kProbe, sizeof(kProbe)))
        return false;

    uint8_t reply[4] {};
    if (port.readI2cBlockData(addr, 0xAB, reply, sizeof(reply)) < 4)
        return false;

    // Reject DDC/EDID echo mirrors (all 0xAB) and empty buses (all 0x00).
    if (reply[0] != 0xAB)
        return false;
    if (reply[1] == 0xAB && reply[2] == 0xAB && reply[3] == 0xAB)
        return false;
    return true;
}

} // namespace

GigabyteFusion2GpuDevice::GigabyteFusion2GpuDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool GigabyteFusion2GpuDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const RgbColor c0 = colors.isEmpty() ? RgbColor{0, 0, 0} : colors[0];
    const RgbColor c1 = (colors.size() > 1) ? colors[1] : c0;

    uint8_t modePkt[8] = {kGigaRegMode, kGigaModeStatic, 0x02, kGigaMaxBrightness, 0x00, 0x01, 0x00, 0x00};
    uint8_t colPkt[8] = {kGigaRegColorLeftMid, kGigaModeStatic, c0.r, c0.g, c0.b, c1.r, c1.g, c1.b};
    uint8_t singlePkt[8] = {kGigaRegColor, c0.r, c0.g, c0.b, 0x01, 0x00, 0x00, 0x00};

    const bool ok = m_port.writeRawI2c(m_addr, modePkt, sizeof(modePkt))
        && m_port.writeRawI2c(m_addr, colPkt, sizeof(colPkt))
        && m_port.writeRawI2c(m_addr, singlePkt, sizeof(singlePkt));
    if (ok)
        m_info.previewColor = c0;
    return ok;
}

SapphireNitroGpuDevice::SapphireNitroGpuDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool SapphireNitroGpuDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const RgbColor c = colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first();
    const bool isOff = (c.r == 0 && c.g == 0 && c.b == 0);

    if (!m_modeInitialized) {
        m_port.writeByteData(m_addr, kSapphireRegExtCtrl, 0x00);
        m_port.writeByteData(m_addr, kSapphireRegBrightness, 0xFF);
        m_modeInitialized = true;
    }

    bool ok = true;
    if (isOff) {
        ok = m_port.writeByteData(m_addr, kSapphireRegMode, kSapphireModeOff);
    } else {
        ok = m_port.writeByteData(m_addr, kSapphireRegMode, kSapphireModeCustom)
            && m_port.writeByteData(m_addr, kSapphireRegRed, c.r)
            && m_port.writeByteData(m_addr, kSapphireRegGreen, c.g)
            && m_port.writeByteData(m_addr, kSapphireRegBlue, c.b);
    }

    if (ok)
        m_info.previewColor = c;
    return ok;
}

void scanExtraGpuDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    bool foundGigabyte = false;
    bool foundSapphire = false;

    for (const auto &bus : i2cAdapters) {
        if (bus.pciVendor != kPciVendorAmd && bus.pciVendor != kPciVendorNvidia)
            continue;

        // Gigabyte / AORUS RGB Fusion 2.0 SMBus GPUs
        if (!foundGigabyte && bus.pciSubVendor == kSubVendorGigabyte) {
            if (bus.pciVendor == kPciVendorAmd && !bus.name.contains("OEM", Qt::CaseInsensitive))
                continue;
            if (!bus.accessible) {
                diagnostics.append({
                    QStringLiteral("error"),
                    QStringLiteral("Gigabyte GPU RGB (%1)").arg(bus.devPath),
                    QStringLiteral("Permission denied on %1").arg(bus.devPath),
                    QStringLiteral("Install udev uaccess rules for /dev/i2c-* and reload udev."),
                });
                continue;
            }
            SmbusPort port;
            if (!port.open(bus.devPath))
                continue;
            static constexpr uint8_t kGigaAddrs[] = {0x71, 0x70, 0x62, 0x63, 0x64, 0x65, 0x66, 0x50, 0x51};
            for (uint8_t addr : kGigaAddrs) {
                if (!probeGigabyteGpuHandshake(port, addr))
                    continue;
                RgbDeviceInfo info;
                info.id = QStringLiteral("gigabyte_gpu:%1:%2:0x%3")
                              .arg(bus.pciDevice, 4, 16, QChar('0'))
                              .arg(bus.pciSubDevice, 4, 16, QChar('0'))
                              .arg(addr, 2, 16, QChar('0'));
                info.name = QStringLiteral("Gigabyte RGB Fusion 2.0 GPU");
                info.vendor = QStringLiteral("Gigabyte");
                info.driver = QStringLiteral("gigabyte_fusion2_gpu");
                info.category = DeviceCategory::Gpu;
                info.transport = QStringLiteral("I2C SMBus");
                info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
                info.zones.append({QStringLiteral("gpu"), QStringLiteral("GPU Zones"), 2, 2, 2, false});
                devices.push_back(std::make_unique<GigabyteFusion2GpuDevice>(std::move(port), addr, std::move(info)));
                foundGigabyte = true;
                break;
            }
        }

        // Sapphire Nitro+ Glow V3 AMD GPUs (strictly AMD OEM I2C bus @ 0x55)
        if (!foundSapphire && bus.pciVendor == kPciVendorAmd && bus.pciSubVendor == kSubVendorSapphire
            && bus.name.contains("OEM", Qt::CaseInsensitive)) {
            if (!bus.accessible) {
                diagnostics.append({
                    QStringLiteral("error"),
                    QStringLiteral("Sapphire Nitro+ GPU RGB (%1)").arg(bus.devPath),
                    QStringLiteral("Permission denied on %1").arg(bus.devPath),
                    QStringLiteral("Install udev uaccess rules for /dev/i2c-* and reload udev."),
                });
                continue;
            }
            SmbusPort port;
            if (!port.open(bus.devPath))
                continue;
            constexpr uint8_t kAddr = 0x55;
            const int mode = port.readByteData(kAddr, kSapphireRegMode);
            const int bri = port.readByteData(kAddr, kSapphireRegBrightness);
            if (mode >= 0 && mode <= 0x07 && bri >= 0) {
                RgbDeviceInfo info;
                info.id = QStringLiteral("sapphire_gpu:%1:%2:0x55")
                              .arg(bus.pciDevice, 4, 16, QChar('0'))
                              .arg(bus.pciSubDevice, 4, 16, QChar('0'));
                info.name = QStringLiteral("Sapphire Nitro+ Radeon GPU");
                info.vendor = QStringLiteral("Sapphire");
                info.driver = QStringLiteral("sapphire_nitro_v3");
                info.category = DeviceCategory::Gpu;
                info.transport = QStringLiteral("I2C SMBus");
                info.location = QStringLiteral("%1 @ 0x55").arg(bus.devPath);
                info.zones.append({QStringLiteral("gpu"), QStringLiteral("GPU Shroud"), 1, 1, 1, false});
                devices.push_back(std::make_unique<SapphireNitroGpuDevice>(std::move(port), kAddr, std::move(info)));
                foundSapphire = true;
            }
        }
    }
}
