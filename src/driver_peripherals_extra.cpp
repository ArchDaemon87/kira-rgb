#include "driver_peripherals_extra.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr uint16_t kCoolerMasterVendorId = 0x2516;
constexpr uint16_t kWraithPrismPid = 0x0051;
constexpr uint16_t kCmArgbPid = 0x1011;
constexpr uint16_t kSteelSeriesVendorId = 0x1038;

// QMK OpenRGB Raw HID commands (Usage Page 0xFF60, Usage 0x61)
constexpr uint8_t kQmkGetProtocolVersion = 0x01;
constexpr uint8_t kQmkGetTotalLeds = 0x03;
constexpr uint8_t kQmkSetMode = 0x05;
constexpr uint8_t kQmkDirectSetLeds = 0x08;
constexpr uint8_t kQmkDirectModeId = 0x01;

struct SteelSeriesProduct {
    uint16_t pid;
    const char *name;
    SteelSeriesRivalDevice::Variant variant;
    int zones;
};

constexpr SteelSeriesProduct kSteelSeriesProducts[] = {
    {0x1702, "SteelSeries Rival 100",       SteelSeriesRivalDevice::Variant::Rival100, 1},
    {0x1729, "SteelSeries Rival 110",       SteelSeriesRivalDevice::Variant::Rival100, 1},
    {0x1710, "SteelSeries Rival 300",       SteelSeriesRivalDevice::Variant::Rival300, 2},
    {0x1720, "SteelSeries Rival 310",       SteelSeriesRivalDevice::Variant::Rival300, 2},
    {0x1722, "SteelSeries Sensei 310",      SteelSeriesRivalDevice::Variant::Rival300, 2},
    {0x1724, "SteelSeries Rival 600",       SteelSeriesRivalDevice::Variant::Rival600, 8},
    {0x1830, "SteelSeries Rival 3",         SteelSeriesRivalDevice::Variant::Rival600, 3},
};

const SteelSeriesProduct *findSteelSeriesProduct(uint16_t pid) {
    for (const auto &p : kSteelSeriesProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

} // namespace

// --- AMD Wraith Prism ---

AmdWraithPrismDevice::AmdWraithPrismDevice(HidDevice hid, RgbDeviceInfo info)
    : m_hid(std::move(hid)), m_info(std::move(info)) {}

bool AmdWraithPrismDevice::sendChannelColor(uint8_t channel, RgbColor c) {
    uint8_t buf[65];
    std::memset(buf, 0xFF, sizeof(buf));
    buf[0] = 0x00;
    buf[1] = 0x51;
    buf[2] = 0x2C;
    buf[3] = 0x01;
    buf[4] = 0x00;
    buf[5] = channel;
    buf[6] = 0xFF; // static speed
    buf[7] = 0x00;
    buf[8] = 0x01; // static mode
    buf[9] = 0xFF;
    buf[10] = 0xFF; // full brightness (scaled in software)
    buf[11] = c.r;
    buf[12] = c.g;
    buf[13] = c.b;
    buf[14] = 0x00;
    buf[15] = 0x00;
    buf[16] = 0x00;

    if (m_hid.write(buf, sizeof(buf)) <= 0)
        return false;
    uint8_t resp[64] {};
    m_hid.read(resp, sizeof(resp), 60);
    return true;
}

bool AmdWraithPrismDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_directRemapped) {
        // Assign Logo (0x05), Fan (0x06), and Ring LEDs to direct-controlled channels.
        uint8_t remap[65] {};
        remap[1] = 0x51;
        remap[2] = 0xA0;
        remap[3] = 0x01;
        remap[6] = 0x03;
        remap[9] = 0x05;  // Logo
        remap[10] = 0x06; // Fan
        for (int i = 0x0B; i <= 0x19; ++i)
            remap[i] = 0x00; // Static ring channel
        m_hid.write(remap, sizeof(remap));
        uint8_t resp[64] {};
        m_hid.read(resp, sizeof(resp), 60);
        m_directRemapped = true;
    }

    const RgbColor logo = !colors.isEmpty() ? colors[0] : RgbColor{0, 0, 0};
    const RgbColor fan = (colors.size() > 1) ? colors[1] : logo;
    const RgbColor ring = (colors.size() > 2) ? colors[2] : logo;

    const bool ok = sendChannelColor(0x05, logo)
        && sendChannelColor(0x06, fan)
        && sendChannelColor(0x00, ring);
    if (ok)
        m_info.previewColor = logo;
    return ok;
}

// --- Cooler Master ARGB Controller ---

CoolerMasterArgbDevice::CoolerMasterArgbDevice(HidDevice hid, RgbDeviceInfo info)
    : m_hid(std::move(hid)), m_info(std::move(info)) {}

bool CoolerMasterArgbDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    static constexpr uint8_t kPortIds[5] = {0x01, 0x02, 0x04, 0x08, 0xFE};
    bool ok = true;
    for (int z = 0; z < 5 && z < m_info.zones.size(); ++z) {
        const RgbColor c = (z < colors.size()) ? colors[z] : (colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first());
        uint8_t buf[65] {};
        buf[0] = 0x00;
        buf[1] = 0x80;
        buf[2] = 0x0B;
        buf[3] = 0x02;
        buf[4] = kPortIds[z];
        buf[5] = (z == 4) ? 0x05 : 0x0A; // Static mode (0x05 for 12V RGB, 0x0A for 5V ARGB)
        buf[6] = 0x00;
        buf[7] = 0x02;
        buf[8] = 0xFF;
        buf[9] = c.r;
        buf[10] = c.g;
        buf[11] = c.b;
        if (m_hid.write(buf, sizeof(buf)) <= 0) {
            ok = false;
            continue;
        }
        uint8_t resp[64] {};
        m_hid.read(resp, sizeof(resp), 40);
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

// --- SteelSeries Rival ---

SteelSeriesRivalDevice::SteelSeriesRivalDevice(HidDevice hid, RgbDeviceInfo info, Variant variant)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_variant(variant) {}

bool SteelSeriesRivalDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    const int zones = m_info.totalLeds();
    bool ok = true;
    for (int z = 0; z < zones; ++z) {
        const RgbColor c = (z < colors.size()) ? colors[z] : (colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first());
        if (m_variant == Variant::Rival600) {
            uint8_t pkt[7] = {0x1C, 0x27, 0x00, static_cast<uint8_t>(1u << z), c.r, c.g, c.b};
            if (m_hid.write(pkt, sizeof(pkt)) <= 0)
                ok = false;
        } else {
            uint8_t pkt[10] {};
            pkt[0] = 0x00;
            pkt[1] = (m_variant == Variant::Rival100) ? 0x05 : 0x08;
            pkt[2] = (m_variant == Variant::Rival100) ? 0x00 : static_cast<uint8_t>(z + 1);
            pkt[3] = c.r;
            pkt[4] = c.g;
            pkt[5] = c.b;
            if (m_hid.write(pkt, sizeof(pkt)) <= 0)
                ok = false;
        }
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

// --- QMK OpenRGB Keyboard ---

QmkOpenRgbDevice::QmkOpenRgbDevice(HidDevice hid, RgbDeviceInfo info, int packetSize)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_packetSize(std::max(32, packetSize)) {}

bool QmkOpenRgbDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    const size_t reportBytes = static_cast<size_t>(m_packetSize + 1); // +1 leading report ID 0x00
    if (!m_directModeEnabled) {
        std::vector<uint8_t> modePkt(reportBytes, 0);
        modePkt[0] = 0x00;
        modePkt[1] = kQmkSetMode;
        modePkt[2] = kQmkDirectModeId;
        modePkt[3] = 0x7F; // speed
        modePkt[4] = 0x00;
        modePkt[5] = 0xFF;
        modePkt[6] = 0xFF;
        if (m_hid.write(modePkt.data(), modePkt.size()) <= 0)
            return false;
        m_directModeEnabled = true;
    }

    const int total = m_info.totalLeds();
    const int ledsPerPkt = std::max(1, (m_packetSize - 3) / 3);
    int offset = 0;
    bool ok = true;
    while (offset < total) {
        const int batch = std::min(ledsPerPkt, total - offset);
        std::vector<uint8_t> pkt(reportBytes, 0);
        pkt[0] = 0x00;
        pkt[1] = kQmkDirectSetLeds;
        pkt[2] = static_cast<uint8_t>(offset & 0xFF);
        pkt[3] = static_cast<uint8_t>(batch);
        for (int i = 0; i < batch; ++i) {
            const RgbColor c = (offset + i < colors.size()) ? colors[offset + i] : RgbColor{0, 0, 0};
            pkt[static_cast<size_t>(4 + i * 3 + 0)] = c.r;
            pkt[static_cast<size_t>(4 + i * 3 + 1)] = c.g;
            pkt[static_cast<size_t>(4 + i * 3 + 2)] = c.b;
        }
        if (m_hid.write(pkt.data(), pkt.size()) <= 0) {
            ok = false;
            break;
        }
        offset += batch;
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanExtraPeripheralDevices(const QVector<HidDeviceEntry> &hidEntries,
                                std::vector<std::unique_ptr<RgbDevice>> &devices,
                                QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        // 1. AMD Wraith Prism (0x2516:0x0051, interface 1)
        if (entry.vendorId == kCoolerMasterVendorId && entry.productId == kWraithPrismPid
            && (entry.interfaceNumber == 1 || entry.interfaceNumber == -1)) {
            if (!entry.readable || !entry.writable) {
                diagnostics.append({
                    QStringLiteral("error"), QStringLiteral("AMD Wraith Prism"),
                    QStringLiteral("Permission denied on %1").arg(entry.devPath),
                    QStringLiteral("Install udev uaccess rules for 2516:0051 and reload udev."),
                });
                continue;
            }
            HidDevice hid;
            if (!hid.open(entry.devPath))
                continue;
            RgbDeviceInfo info;
            info.id = QStringLiteral("amd_wraith_prism:2516:0051");
            info.name = QStringLiteral("AMD Wraith Prism");
            info.vendor = QStringLiteral("AMD / Cooler Master");
            info.driver = QStringLiteral("amd_wraith_prism");
            info.category = DeviceCategory::Cooler;
            info.transport = QStringLiteral("USB HID");
            info.location = entry.devPath;
            info.serial = entry.serial;
            info.zones.append({QStringLiteral("logo"), QStringLiteral("Logo"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("fan"), QStringLiteral("Fan"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("ring"), QStringLiteral("Ring"), 1, 1, 1, false});
            devices.push_back(std::make_unique<AmdWraithPrismDevice>(std::move(hid), std::move(info)));
            continue;
        }

        // 2. Cooler Master ARGB Controller (0x2516:0x1011)
        if (entry.vendorId == kCoolerMasterVendorId && entry.productId == kCmArgbPid
            && (entry.interfaceNumber == 0 || entry.interfaceNumber == -1)) {
            if (!entry.readable || !entry.writable) {
                diagnostics.append({
                    QStringLiteral("error"), QStringLiteral("Cooler Master ARGB Controller"),
                    QStringLiteral("Permission denied on %1").arg(entry.devPath),
                    QStringLiteral("Install udev uaccess rules for 2516:1011 and reload udev."),
                });
                continue;
            }
            HidDevice hid;
            if (!hid.open(entry.devPath))
                continue;
            RgbDeviceInfo info;
            info.id = QStringLiteral("cm_argb:2516:1011");
            info.name = QStringLiteral("Cooler Master ARGB Controller");
            info.vendor = QStringLiteral("Cooler Master");
            info.driver = QStringLiteral("coolermaster_argb");
            info.category = DeviceCategory::FanHub;
            info.transport = QStringLiteral("USB HID");
            info.location = entry.devPath;
            info.serial = entry.serial;
            info.zones.append({QStringLiteral("argb1"), QStringLiteral("ARGB Header 1"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("argb2"), QStringLiteral("ARGB Header 2"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("argb3"), QStringLiteral("ARGB Header 3"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("argb4"), QStringLiteral("ARGB Header 4"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("rgb"), QStringLiteral("12V RGB Header"), 1, 1, 1, false});
            devices.push_back(std::make_unique<CoolerMasterArgbDevice>(std::move(hid), std::move(info)));
            continue;
        }

        // 3. SteelSeries Rival Gaming Mice (VID 0x1038)
        if (entry.vendorId == kSteelSeriesVendorId) {
            const auto *ss = findSteelSeriesProduct(entry.productId);
            if (!ss || (entry.interfaceNumber != 0 && entry.interfaceNumber != -1))
                continue;
            if (!entry.readable || !entry.writable) {
                diagnostics.append({
                    QStringLiteral("error"), QString::fromLatin1(ss->name),
                    QStringLiteral("Permission denied on %1").arg(entry.devPath),
                    QStringLiteral("Install udev uaccess rules for 1038:%1 and reload udev.")
                        .arg(entry.productId, 4, 16, QChar('0')),
                });
                continue;
            }
            HidDevice hid;
            if (!hid.open(entry.devPath))
                continue;
            RgbDeviceInfo info;
            info.id = QStringLiteral("steelseries:1038:%1").arg(entry.productId, 4, 16, QChar('0'));
            info.name = QString::fromLatin1(ss->name);
            info.vendor = QStringLiteral("SteelSeries");
            info.driver = QStringLiteral("steelseries_rival");
            info.category = DeviceCategory::Peripheral;
            info.transport = QStringLiteral("USB HID");
            info.location = entry.devPath;
            info.serial = entry.serial;
            info.zones.append({QStringLiteral("zones"), QStringLiteral("Mouse Zones"), ss->zones, ss->zones, ss->zones, false});
            devices.push_back(std::make_unique<SteelSeriesRivalDevice>(std::move(hid), std::move(info), ss->variant));
            continue;
        }

        // 4. QMK OpenRGB Keyboards (Raw HID Usage Page 0xFF60, Usage 0x61 — skip stock ZSA Moonlander)
        if (entry.usagePage == 0xFF60 && entry.usage == 0x61 && entry.readable && entry.writable) {
            if (entry.vendorId == 0x3297 && entry.productId == 0x1969)
                continue; // Stock ZSA firmware uses Oryx/Keymapp, not QMK OpenRGB.
            HidDevice hid;
            if (!hid.open(entry.devPath))
                continue;
            const int pktSize = (entry.outputReportBytes >= 32 && entry.outputReportBytes <= 64)
                ? entry.outputReportBytes
                : 32;
            std::vector<uint8_t> req(static_cast<size_t>(pktSize + 1), 0);
            req[0] = 0x00;
            req[1] = kQmkGetProtocolVersion;
            hid.flushInput();
            if (hid.write(req.data(), req.size()) <= 0)
                continue;
            std::vector<uint8_t> resp(static_cast<size_t>(pktSize), 0);
            const int n = hid.read(resp.data(), resp.size(), 80);
            // QMK OpenRGB replies with [cmd=0x01, protoVersion >= 9 && <= 0x20].
            if (n < 2 || resp[0] != kQmkGetProtocolVersion || resp[1] < 9 || resp[1] > 0x20)
                continue;

            int totalLeds = 64;
            req.assign(static_cast<size_t>(pktSize + 1), 0);
            req[1] = kQmkGetTotalLeds;
            if (hid.write(req.data(), req.size()) > 0 && hid.read(resp.data(), resp.size(), 80) >= 2 && resp[0] == kQmkGetTotalLeds) {
                if (resp[1] > 0)
                    totalLeds = resp[1];
            }

            RgbDeviceInfo info;
            info.id = QStringLiteral("qmk_openrgb:%1:%2")
                          .arg(entry.vendorId, 4, 16, QChar('0'))
                          .arg(entry.productId, 4, 16, QChar('0'));
            info.name = entry.name.isEmpty() ? QStringLiteral("QMK OpenRGB Keyboard") : entry.name;
            info.vendor = QStringLiteral("QMK");
            info.driver = QStringLiteral("qmk_openrgb");
            info.category = DeviceCategory::Peripheral;
            info.transport = QStringLiteral("USB Raw HID");
            info.location = entry.devPath;
            info.serial = entry.serial;
            info.zones.append({QStringLiteral("keys"), QStringLiteral("Per-Key Matrix"), totalLeds, totalLeds, totalLeds, false});
            devices.push_back(std::make_unique<QmkOpenRgbDevice>(std::move(hid), std::move(info), pktSize));
        }
    }
}
