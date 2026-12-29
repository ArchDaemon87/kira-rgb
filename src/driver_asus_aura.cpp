#include "driver_asus_aura.h"

#include <QFile>
#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kAsusVendorId = 0x0B05;
constexpr uint16_t kSupportedPids[] = {
    0x1867, 0x1872, 0x18A3, 0x18A5,
    0x18F3, 0x1939, 0x19AF, 0x1AA6, 0x1BED,
};
constexpr size_t kReportSize = 65;
constexpr uint8_t kCmdPrefix = 0xEC;
constexpr uint8_t kDirectFixedChannel = 0x04;
constexpr int kMaxLedsPerPacket = 20;
constexpr int kDefaultArgbHeaderLeds = 120;
constexpr int kMaxArgbHeaderLeds = 500;

bool isSupportedAuraPid(uint16_t pid) {
    for (uint16_t p : kSupportedPids) {
        if (p == pid)
            return true;
    }
    return false;
}

QString readDmiBoardName() {
    QFile f("/sys/class/dmi/id/board_name");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

} // namespace

AsusAuraMainboardDevice::AsusAuraMainboardDevice(HidDevice hid, RgbDeviceInfo info,
                                                 bool hasFixedZone, int argbHeaderCount)
    : m_hid(std::move(hid))
    , m_info(std::move(info))
    , m_hasFixedZone(hasFixedZone)
    , m_argbHeaderCount(argbHeaderCount) {}

bool AsusAuraMainboardDevice::enableDirectMode() {
    // Switch Gen2 Aura controllers into Gen1 direct addressable mode before enabling Direct channels.
    uint8_t gen1Init[kReportSize] {};
    gen1Init[0] = kCmdPrefix;
    gen1Init[1] = 0x52;
    gen1Init[2] = 0x53;
    gen1Init[3] = 0x00;
    gen1Init[4] = 0x01;
    m_hid.write(gen1Init, sizeof(gen1Init));

    // 0xEC 0x35 layout: [0xEC, 0x35, effect_channel, 0x00, save_flag (0=volatile), mode (0xFF=Direct)].
    // Channel numbering: Fixed Mainboard = 0x00 (when present), ARGB headers = (hasFixed ? 1 : 0) + idx.
    auto sendMode = [&](uint8_t effectChannel) -> bool {
        uint8_t buf[kReportSize] {};
        buf[0] = kCmdPrefix;
        buf[1] = 0x35;
        buf[2] = effectChannel;
        buf[3] = 0x00;
        buf[4] = 0x00; // Volatile (never write to flash on direct updates)
        buf[5] = 0xFF; // Direct software control
        return m_hid.write(buf, sizeof(buf)) > 0;
    };

    bool ok = true;
    uint8_t nextEffectChannel = 0;
    if (m_hasFixedZone) {
        if (!sendMode(nextEffectChannel))
            ok = false;
        ++nextEffectChannel;
    }
    for (int ch = 0; ch < m_argbHeaderCount; ++ch) {
        if (!sendMode(static_cast<uint8_t>(nextEffectChannel + ch)))
            ok = false;
    }

    m_directEnabled = ok;
    return ok;
}

bool AsusAuraMainboardDevice::sendDirectChannel(uint8_t channelId, const RgbColor *colors, int count) {
    if (count <= 0)
        return true;

    int sent = 0;
    uint8_t ch = channelId;
    while (sent < count) {
        const int remaining = count - sent;
        const bool isLast = (remaining <= kMaxLedsPerPacket);
        const int chunk = isLast ? remaining : kMaxLedsPerPacket;

        uint8_t buf[kReportSize] {};
        buf[0] = kCmdPrefix;
        buf[1] = 0x40;
        buf[2] = isLast ? static_cast<uint8_t>(ch | 0x80) : ch;
        buf[3] = static_cast<uint8_t>(sent & 0xFF);
        buf[4] = static_cast<uint8_t>(chunk);

        for (int i = 0; i < chunk; ++i) {
            const RgbColor c = colors[sent + i];
            buf[5 + i * 3 + 0] = c.r;
            buf[5 + i * 3 + 1] = c.g;
            buf[5 + i * 3 + 2] = c.b;
        }

        if (m_hid.write(buf, sizeof(buf)) <= 0)
            return false;

        sent += chunk;
        if (sent > 0xFF)
            ch |= 0x10;
    }
    return true;
}

bool AsusAuraMainboardDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_directEnabled && !enableDirectMode())
        return false;

    bool ok = true;
    int offset = 0;
    int argbIdx = 0;
    for (int z = 0; z < m_info.zones.size(); ++z) {
        const int count = m_info.zones[z].ledCount;
        QVector<RgbColor> slice;
        slice.reserve(count);
        for (int i = 0; i < count; ++i) {
            slice.append((offset + i < colors.size()) ? colors[offset + i] : RgbColor{0, 0, 0});
        }
        offset += count;

        uint8_t hwChannel = 0;
        if (m_hasFixedZone && z == 0) {
            hwChannel = kDirectFixedChannel;
        } else {
            hwChannel = static_cast<uint8_t>(argbIdx++);
        }
        if (!sendDirectChannel(hwChannel, slice.constData(), slice.size()))
            ok = false;
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanAsusAuraDevices(const QVector<HidDeviceEntry> &hidEntries,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kAsusVendorId || !isSupportedAuraPid(entry.productId))
            continue;
        // Aura USB lighting interface uses vendor-defined Usage Page 0xFF72, Usage 0xA1.
        if (entry.usagePage != 0 && (entry.usagePage != 0xFF72 || entry.usage != 0xA1))
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QStringLiteral("ASUS Aura Mainboard"),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 0b05:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath)) {
            diagnostics.append({
                QStringLiteral("warning"),
                QStringLiteral("ASUS Aura Mainboard"),
                QStringLiteral("Could not open %1").arg(entry.devPath),
                QStringLiteral("Check whether another RGB controller is holding the device."),
            });
            continue;
        }

        // Verify firmware handshake (0xEC 0x82 -> reply byte 1 == 0x02).
        QString firmware;
        hid.flushInput();
        uint8_t fwReq[kReportSize] {};
        fwReq[0] = kCmdPrefix;
        fwReq[1] = 0x82;
        if (hid.write(fwReq, sizeof(fwReq)) <= 0)
            continue;
        {
            uint8_t resp[kReportSize] {};
            const int n = hid.read(resp, sizeof(resp), 250);
            if (n < 18 || resp[1] != 0x02)
                continue;
            firmware = QString::fromLatin1(reinterpret_cast<const char *>(&resp[2]), 16)
                           .split(QChar('\0'))
                           .first()
                           .trimmed();
        }

        // Query hardware config table (0xEC 0xB0 -> reply byte 1 == 0x30).
        // Config table begins at byte 4:
        //   resp[6]  (table[0x02]): ARGB header count
        //   resp[31] (table[0x1B]): fixed onboard RGB LED count
        int fixedLeds = 9;
        int argbHeaders = 2;
        uint8_t cfgReq[kReportSize] {};
        cfgReq[0] = kCmdPrefix;
        cfgReq[1] = 0xB0;
        if (hid.write(cfgReq, sizeof(cfgReq)) > 0) {
            uint8_t resp[kReportSize] {};
            const int n = hid.read(resp, sizeof(resp), 250);
            if (n >= 32 && resp[1] == 0x30) {
                const int hwArgb = resp[6];
                const int hwFixed = resp[31];
                if (hwArgb >= 0 && hwArgb <= 4)
                    argbHeaders = hwArgb;
                if (hwFixed >= 0 && hwFixed <= 32)
                    fixedLeds = hwFixed;
            }
        }

        const QString boardName = readDmiBoardName();
        RgbDeviceInfo info;
        info.id = QStringLiteral("asus_aura:0b05:%1").arg(entry.productId, 4, 16, QChar('0'));
        info.name = boardName.isEmpty()
            ? QStringLiteral("ASUS Aura Mainboard")
            : QStringLiteral("ASUS %1").arg(boardName);
        info.vendor = QStringLiteral("ASUS");
        info.driver = QStringLiteral("asus_aura_usb");
        info.category = DeviceCategory::Motherboard;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.firmware = firmware;
        info.serial = entry.serial;

        const bool hasFixed = (fixedLeds > 0);
        if (hasFixed) {
            info.zones.append({
                QStringLiteral("mainboard"),
                QStringLiteral("Aura Mainboard"),
                fixedLeds,
                fixedLeds,
                fixedLeds,
                false,
            });
        }
        // Auto-configure 3-pin 5V ARGB headers to 120 LEDs so case strips and daisy-chained
        // ARGB devices respond out of the box without manual resizing.
        for (int h = 1; h <= argbHeaders; ++h) {
            info.zones.append({
                QStringLiteral("argb%1").arg(h),
                QStringLiteral("Addressable RGB Header %1").arg(h),
                kDefaultArgbHeaderLeds,
                0,
                kMaxArgbHeaderLeds,
                true,
            });
        }

        devices.push_back(std::make_unique<AsusAuraMainboardDevice>(
            std::move(hid), std::move(info), hasFixed, argbHeaders));
    }
}
