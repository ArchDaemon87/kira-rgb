#include "driver_dram_extra.h"

#include <QThread>

namespace {

constexpr uint8_t kFuryRegModel = 0x06;
constexpr uint8_t kFuryRegApply = 0x08;
constexpr uint8_t kFuryRegMode = 0x09;
constexpr uint8_t kFuryRegBrightness = 0x20;
constexpr uint8_t kFuryRegBaseRed = 0x50;
constexpr uint8_t kFuryBeginTransfer = 0x53;
constexpr uint8_t kFuryEndTransfer = 0x44;
constexpr uint8_t kFuryModeDirect = 0x10;

uint16_t swap16(uint16_t v) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

bool isHostDramSmbus(const I2cAdapterEntry &bus) {
    return bus.name.contains("PIIX4", Qt::CaseInsensitive)
        || bus.name.contains("I801", Qt::CaseInsensitive)
        || bus.name.contains("NCT6775", Qt::CaseInsensitive)
        || bus.name.contains("FCH", Qt::CaseInsensitive);
}

int readCrucialReg(SmbusPort &port, uint8_t addr, uint16_t reg) {
    if (!port.writeWordData(addr, 0x00, swap16(reg)))
        return -1;
    return port.readByteData(addr, 0x81);
}

bool testCrucialAddress(SmbusPort &port, uint8_t addr) {
    if (port.readByte(addr) < 0)
        return false;
    for (int r = 0xA0; r < 0xB0; ++r) {
        if (port.readByteData(addr, static_cast<uint8_t>(r)) != (r - 0xA0))
            return false;
    }

    auto hasMicronAt = [&](uint16_t base) {
        QByteArray s;
        for (uint16_t i = 0; i < 6; ++i) {
            const int b = readCrucialReg(port, addr, static_cast<uint16_t>(base + i));
            if (b < 0)
                return false;
            s.append(static_cast<char>(b));
        }
        return s == "Micron";
    };
    return hasMicronAt(0x1025) || hasMicronAt(0x1030);
}

bool isKnownFuryModel(int code, bool *isDdr5Out) {
    switch (code) {
    case 0x10: // Beast DDR5
    case 0x11: // Renegade DDR5
    case 0x12: // Beast White DDR5
    case 0x15: // Beast 2 DDR5
        if (isDdr5Out) *isDdr5Out = true;
        return true;
    case 0x21: // Beast White DDR4
    case 0x23: // Beast DDR4
        if (isDdr5Out) *isDdr5Out = false;
        return true;
    default:
        return false;
    }
}

bool testKingstonFuryAddress(SmbusPort &port, uint8_t addr, bool *isDdr5Out) {
    if (!port.writeByteData(addr, kFuryRegApply, kFuryBeginTransfer))
        return false;
    QThread::msleep(5);

    static constexpr char kSig[4] = {'F', 'U', 'R', 'Y'};
    bool match = true;
    for (int i = 1; i <= 4; ++i) {
        const int w = port.readWordData(addr, static_cast<uint8_t>(i));
        QThread::msleep(5);
        if (w < 0 || w == 0xFFFF || static_cast<char>((w >> 8) & 0xFF) != kSig[i - 1]) {
            match = false;
            break;
        }
    }

    if (match) {
        const int modelWord = port.readWordData(addr, kFuryRegModel);
        QThread::msleep(5);
        if (modelWord < 0 || modelWord == 0xFFFF || !isKnownFuryModel((modelWord >> 8) & 0xFF, isDdr5Out))
            match = false;
    }

    port.writeByteData(addr, kFuryRegApply, kFuryEndTransfer);
    QThread::msleep(5);
    return match;
}

} // namespace

CrucialBallistixDramDevice::CrucialBallistixDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool CrucialBallistixDramDevice::writeRegisterBlock(uint16_t reg, const uint8_t *data, uint8_t len) {
    if (!m_port.writeWordData(m_addr, 0x00, swap16(reg)))
        return false;
    if (m_port.writeBlockData(m_addr, 0x03, data, len))
        return true;
    for (uint8_t i = 0; i < len; ++i) {
        if (!m_port.writeByteData(m_addr, 0x01, data[i]))
            return false;
    }
    return true;
}

bool CrucialBallistixDramDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    uint8_t rBlk[8] {};
    uint8_t gBlk[8] {};
    uint8_t bBlk[8] {};
    for (int i = 0; i < 8; ++i) {
        const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
        rBlk[i] = c.r;
        gBlk[i] = c.g;
        bBlk[i] = c.b;
    }

    const bool ok = writeRegisterBlock(0x8300, rBlk, 8)
        && writeRegisterBlock(0x8340, gBlk, 8)
        && writeRegisterBlock(0x8380, bBlk, 8);
    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

KingstonFuryDramDevice::KingstonFuryDramDevice(SmbusPort port, uint8_t address, RgbDeviceInfo info)
    : m_port(std::move(port)), m_addr(address), m_info(std::move(info)) {}

bool KingstonFuryDramDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_port.isOpen())
        return false;

    const int count = m_info.totalLeds();
    if (!m_port.writeByteData(m_addr, kFuryRegApply, kFuryBeginTransfer))
        return false;
    QThread::msleep(4);

    bool ok = true;
    if (!m_directInitialized) {
        ok = m_port.writeByteData(m_addr, kFuryRegMode, kFuryModeDirect)
            && m_port.writeByteData(m_addr, kFuryRegBrightness, 100);
        m_directInitialized = ok;
    }

    for (int i = 0; ok && i < count && i < 12; ++i) {
        const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
        const uint8_t base = static_cast<uint8_t>(kFuryRegBaseRed + i * 3);
        ok = m_port.writeByteData(m_addr, base + 0, c.r)
            && m_port.writeByteData(m_addr, base + 1, c.g)
            && m_port.writeByteData(m_addr, base + 2, c.b);
    }

    if (!m_port.writeByteData(m_addr, kFuryRegApply, kFuryEndTransfer))
        ok = false;

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanExtraDramDevices(const QVector<I2cAdapterEntry> &i2cAdapters,
                          std::vector<std::unique_ptr<RgbDevice>> &devices,
                          QVector<HardwareDiagnostic> & /*diagnostics*/) {
    int crucialSlot = 0;
    int furySlot = 0;

    for (const auto &bus : i2cAdapters) {
        if (!isHostDramSmbus(bus) || !bus.accessible)
            continue;

        SmbusPort probe;
        if (!probe.open(bus.devPath))
            continue;

        // 1. Crucial Ballistix RGB (Micron)
        static constexpr uint8_t kCrucialAddrs[] = {0x39, 0x3A, 0x3B, 0x3C, 0x20, 0x21, 0x22, 0x23};
        for (uint8_t addr : kCrucialAddrs) {
            if (!testCrucialAddress(probe, addr))
                continue;
            SmbusPort devPort;
            if (!devPort.open(bus.devPath))
                continue;
            ++crucialSlot;
            RgbDeviceInfo info;
            info.id = QStringLiteral("crucial_dram:%1:0x%2").arg(bus.busNumber).arg(addr, 2, 16, QChar('0'));
            info.name = QStringLiteral("Crucial Ballistix RGB #%1").arg(crucialSlot);
            info.vendor = QStringLiteral("Crucial");
            info.driver = QStringLiteral("crucial_ballistix_dram");
            info.category = DeviceCategory::Memory;
            info.transport = QStringLiteral("I2C SMBus");
            info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
            info.zones.append({QStringLiteral("dimm"), QStringLiteral("DIMM Bar"), 8, 8, 8, false});
            devices.push_back(std::make_unique<CrucialBallistixDramDevice>(std::move(devPort), addr, std::move(info)));
        }

        // 2. Kingston Fury Beast / Renegade DDR4 & DDR5 RGB
        for (uint8_t addr = 0x60; addr <= 0x67; ++addr) {
            bool isDdr5 = false;
            if (!testKingstonFuryAddress(probe, addr, &isDdr5))
                continue;
            SmbusPort devPort;
            if (!devPort.open(bus.devPath))
                continue;
            ++furySlot;
            const int leds = isDdr5 ? 12 : 10;
            RgbDeviceInfo info;
            info.id = QStringLiteral("kingston_fury:%1:0x%2").arg(bus.busNumber).arg(addr, 2, 16, QChar('0'));
            info.name = QStringLiteral("Kingston Fury %1 RGB #%2").arg(isDdr5 ? "DDR5" : "DDR4").arg(furySlot);
            info.vendor = QStringLiteral("Kingston");
            info.driver = QStringLiteral("kingston_fury_dram");
            info.category = DeviceCategory::Memory;
            info.transport = QStringLiteral("I2C SMBus");
            info.location = QStringLiteral("%1 @ 0x%2").arg(bus.devPath).arg(addr, 2, 16, QChar('0'));
            info.zones.append({QStringLiteral("dimm"), QStringLiteral("DIMM Bar"), leds, leds, leds, false});
            devices.push_back(std::make_unique<KingstonFuryDramDevice>(std::move(devPort), addr, std::move(info)));
        }
    }
}
