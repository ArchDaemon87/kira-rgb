#include "driver_gigabyte_fusion2_usb.h"

#include <QFile>
#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kIteVendorId = 0x048D;
constexpr uint16_t kSupportedPids[] = {0x8297, 0x5702, 0x5711};
constexpr size_t kReportSize = 64;
constexpr uint8_t kReportId = 0xCC;
constexpr uint8_t kHdrDled1Argb = 0x58;
constexpr uint8_t kHdrDled2Argb = 0x59;
constexpr int kMaxLedsPerPacket = 19;
constexpr int kOnboardZoneCount = 6; // Onboard motherboard zones 0..5

bool isSupportedFusionPid(uint16_t pid) {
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

GigabyteFusion2UsbDevice::GigabyteFusion2UsbDevice(HidDevice hid, RgbDeviceInfo info, uint16_t productId)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_productId(productId) {}

bool GigabyteFusion2UsbDevice::sendCcReport(uint8_t a, uint8_t b, uint8_t c) {
    uint8_t buf[kReportSize] {};
    buf[0] = kReportId;
    buf[1] = a;
    buf[2] = b;
    buf[3] = c;
    return m_hid.sendFeatureReport(buf, sizeof(buf)) >= 0;
}

bool GigabyteFusion2UsbDevice::setSingleZoneColor(int zoneIdx, RgbColor c) {
    uint8_t buf[kReportSize] {};
    buf[0] = kReportId;
    buf[1] = static_cast<uint8_t>(0x20 + zoneIdx);
    const uint32_t mask = 1u << static_cast<unsigned>(zoneIdx);
    buf[2] = static_cast<uint8_t>(mask & 0xFF);
    buf[3] = static_cast<uint8_t>((mask >> 8) & 0xFF);
    buf[4] = static_cast<uint8_t>((mask >> 16) & 0xFF);
    buf[5] = static_cast<uint8_t>((mask >> 24) & 0xFF);
    buf[11] = 0x01; // EFFECT_STATIC
    buf[12] = 0xFF; // max brightness (software-scaled via RGB)
    buf[13] = 0x00;
    // IT8297/IT57xx PktEffect stores color0 as BGR in bytes 14..16.
    buf[14] = c.b;
    buf[15] = c.g;
    buf[16] = c.r;
    return m_hid.sendFeatureReport(buf, sizeof(buf)) >= 0;
}

bool GigabyteFusion2UsbDevice::setArgbStripColors(uint8_t stripHeader, const RgbColor *colors, int count) {
    if (count <= 0)
        return true;

    int sent = 0;
    while (sent < count) {
        const int batch = std::min(kMaxLedsPerPacket, count - sent);
        uint8_t buf[kReportSize] {};
        buf[0] = kReportId;
        buf[1] = stripHeader;
        const uint16_t byteOffset = static_cast<uint16_t>(sent * 3);
        buf[2] = static_cast<uint8_t>(byteOffset & 0xFF);
        buf[3] = static_cast<uint8_t>((byteOffset >> 8) & 0xFF);
        buf[4] = static_cast<uint8_t>(batch * 3);

        for (int i = 0; i < batch; ++i) {
            const RgbColor &c = colors[sent + i];
            const size_t off = 5 + static_cast<size_t>(i * 3);
            // Default IT8297 ARGB byte order is GRB.
            buf[off + 0] = c.g;
            buf[off + 1] = c.r;
            buf[off + 2] = c.b;
        }

        if (m_hid.sendFeatureReport(buf, sizeof(buf)) < 0)
            return false;
        sent += batch;
    }
    return true;
}

bool GigabyteFusion2UsbDevice::applyEffects() {
    return sendCcReport(0x28, 0xFF, m_productId == 0x5711 ? 0x07 : 0x00);
}

bool GigabyteFusion2UsbDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_initialized) {
        // Enable software-addressable control on D_LED1 & D_LED2 headers (bitmask 0x03).
        sendCcReport(0x32, 0x03, 0x00);
        m_initialized = true;
    }

    int cursor = 0;
    bool ok = true;

    // Zone 0: Onboard zones (6 single-LED channels).
    if (!m_info.zones.isEmpty()) {
        const int onboardLeds = std::min(kOnboardZoneCount, m_info.zones[0].ledCount);
        for (int i = 0; i < onboardLeds; ++i) {
            const RgbColor c = (cursor < colors.size()) ? colors[cursor] : RgbColor{0, 0, 0};
            ++cursor;
            if (!setSingleZoneColor(i, c))
                ok = false;
        }
        if (!applyEffects())
            ok = false;
    }

    // Zones 1..2: Addressable D_LED1 and D_LED2 headers.
    static constexpr uint8_t kStripHeaders[2] = {kHdrDled1Argb, kHdrDled2Argb};
    for (int z = 1; z < m_info.zones.size() && z <= 2; ++z) {
        const int count = m_info.zones[z].ledCount;
        if (count <= 0)
            continue;
        QVector<RgbColor> strip;
        strip.reserve(count);
        for (int i = 0; i < count; ++i) {
            strip.append(cursor < colors.size() ? colors[cursor] : RgbColor{0, 0, 0});
            ++cursor;
        }
        if (!setArgbStripColors(kStripHeaders[z - 1], strip.constData(), strip.size()))
            ok = false;
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanGigabyteFusion2UsbDevices(const QVector<HidDeviceEntry> &hidEntries,
                                   std::vector<std::unique_ptr<RgbDevice>> &devices,
                                   QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kIteVendorId || !isSupportedFusionPid(entry.productId))
            continue;

        const QString board = readDmiBoardName();
        const QString name = board.isEmpty()
            ? QStringLiteral("Gigabyte RGB Fusion 2.0 USB")
            : QStringLiteral("Gigabyte %1").arg(board);

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                name,
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 048d:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        // Read hardware info report (0xCC 0x60) to confirm IT8297/IT57xx firmware.
        uint8_t req[kReportSize] {};
        req[0] = kReportId;
        req[1] = 0x60;
        hid.sendFeatureReport(req, sizeof(req));
        uint8_t resp[kReportSize] {};
        resp[0] = kReportId;
        QString fw;
        if (hid.getFeatureReport(resp, sizeof(resp)) >= 12) {
            fw = QStringLiteral("%1.%2.%3.%4").arg(resp[4]).arg(resp[5]).arg(resp[6]).arg(resp[7]);
        }

        RgbDeviceInfo info;
        info.id = QStringLiteral("gigabyte_fusion2:%1:%2")
                      .arg(entry.vendorId, 4, 16, QChar('0'))
                      .arg(entry.productId, 4, 16, QChar('0'));
        info.name = name;
        info.vendor = QStringLiteral("Gigabyte");
        info.driver = QStringLiteral("gigabyte_fusion2_usb");
        info.category = DeviceCategory::Motherboard;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;
        info.firmware = fw;
        info.zones.append({QStringLiteral("onboard"), QStringLiteral("Mainboard LEDs"), kOnboardZoneCount, kOnboardZoneCount, kOnboardZoneCount, false});
        const int maxStrip = (entry.productId == 0x8297) ? 512 : 256;
        info.zones.append({QStringLiteral("dled1"), QStringLiteral("D_LED1 Addressable Header"), 60, 0, maxStrip, true});
        info.zones.append({QStringLiteral("dled2"), QStringLiteral("D_LED2 Addressable Header"), 60, 0, maxStrip, true});

        devices.push_back(std::make_unique<GigabyteFusion2UsbDevice>(std::move(hid), std::move(info), entry.productId));
    }
}
