#include "driver_lianli.h"

#include <QThread>
#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kLianLiVendorId = 0x0CF2;
constexpr uint8_t kReportId = 0xE0;
constexpr int kChannelCount = 4;
constexpr int kMaxFansPerChannel = 4;
constexpr int kLedsPerFan = 16;
constexpr int kColorPacketBytes = 2 + (kMaxFansPerChannel * kLedsPerFan * 3); // 194 (0xC2)
constexpr int kCmdPacketBytes = 11;

struct LianLiProduct {
    uint16_t pid;
    const char *name;
    const char *variant;
};

constexpr LianLiProduct kSupportedProducts[] = {
    {0xA100, "Lian Li UNI Hub - SL", "SL"},
    {0x7750, "Lian Li UNI Hub - SL", "SL"},
    {0xA101, "Lian Li UNI Hub - AL", "AL"},
    {0xA102, "Lian Li UNI Hub - SL Infinity", "SL-Infinity"},
    {0xA103, "Lian Li UNI Hub - SL V2", "SL V2"},
    {0xA104, "Lian Li UNI Hub - AL V2", "AL V2"},
    {0xA105, "Lian Li UNI Hub - SL V2", "SL V2"},
};

const LianLiProduct *findProduct(uint16_t pid) {
    for (const auto &p : kSupportedProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

} // namespace

LianLiUniHubDevice::LianLiUniHubDevice(HidDevice hid, RgbDeviceInfo info, uint16_t productId)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_productId(productId) {}

bool LianLiUniHubDevice::configureChannels() {
    bool ok = true;
    for (int ch = 0; ch < m_info.zones.size() && ch < kChannelCount; ++ch) {
        if (!sendChannelFanCount(ch, m_info.zones[ch].ledCount))
            ok = false;
    }
    if (!sendUnmergedMode())
        ok = false;
    m_channelsConfigured = ok;
    return ok;
}

bool LianLiUniHubDevice::sendChannelFanCount(int channel, int fanCount) {
    uint8_t buf[kCmdPacketBytes] {};
    buf[0] = kReportId;
    buf[1] = 0x10;
    buf[2] = 0x32;
    buf[3] = static_cast<uint8_t>((channel << 4) | (qBound(0, fanCount, kMaxFansPerChannel) & 0x0F));
    const bool ok = m_hid.write(buf, sizeof(buf)) > 0;
    QThread::msleep(6);
    return ok;
}

bool LianLiUniHubDevice::sendUnmergedMode() {
    uint8_t buf[kCmdPacketBytes] {};
    buf[0] = kReportId;
    buf[1] = 0x10;
    buf[2] = 0x34;
    const bool ok = m_hid.write(buf, sizeof(buf)) > 0;
    QThread::msleep(6);
    return ok;
}

bool LianLiUniHubDevice::sendChannelColors(int channel, const QVector<RgbColor> &fanColors) {
    // Full 194-byte packet: [0xE0, 0x30+channel, 4 fans * 16 LEDs * 3 bytes (R, B, G)].
    // Sending all 194 bytes avoids the 8-byte truncation bug that leaves later fans stale.
    uint8_t buf[kColorPacketBytes] {};
    buf[0] = kReportId;
    buf[1] = static_cast<uint8_t>(0x30 + channel);

    const int fans = std::min<int>(fanColors.size(), kMaxFansPerChannel);
    for (int f = 0; f < fans; ++f) {
        const RgbColor c = fanColors[f];
        const int base = 2 + f * kLedsPerFan * 3;
        for (int led = 0; led < kLedsPerFan; ++led) {
            const int off = base + led * 3;
            buf[off + 0] = c.r;
            buf[off + 1] = c.b; // Lian Li UNI Hub SL uses R-B-G wire order.
            buf[off + 2] = c.g;
        }
    }

    const bool ok = m_hid.write(buf, sizeof(buf)) > 0;
    QThread::msleep(6);
    return ok;
}

bool LianLiUniHubDevice::sendChannelStaticMode(int channel) {
    uint8_t buf[kCmdPacketBytes] {};
    buf[0] = kReportId;
    buf[1] = static_cast<uint8_t>(0x10 + channel);
    buf[2] = 0x01; // Static per-LED mode
    buf[3] = 0x02; // Default speed byte
    buf[4] = 0x00; // Direction
    buf[5] = 0x00; // 100% hardware brightness (scaling handled in software)
    const bool ok = m_hid.write(buf, sizeof(buf)) > 0;
    QThread::msleep(6);
    return ok;
}

bool LianLiUniHubDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_channelsConfigured)
        configureChannels();

    int cursor = 0;
    bool ok = true;
    for (int ch = 0; ch < m_info.zones.size() && ch < kChannelCount; ++ch) {
        const int count = m_info.zones[ch].ledCount;
        QVector<RgbColor> fanColors;
        fanColors.reserve(count);
        for (int i = 0; i < count; ++i) {
            fanColors.append(cursor < colors.size() ? colors[cursor] : RgbColor{0, 0, 0});
            ++cursor;
        }
        if (!sendChannelColors(ch, fanColors))
            ok = false;
        if (!sendChannelStaticMode(ch))
            ok = false;
    }

    if (!colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

bool LianLiUniHubDevice::resizeZone(int zoneIndex, int newCount) {
    if (!RgbDevice::resizeZone(zoneIndex, newCount))
        return false;
    m_channelsConfigured = false;
    return true;
}

void scanLianLiDevices(const QVector<HidDeviceEntry> &hidEntries,
                       std::vector<std::unique_ptr<RgbDevice>> &devices,
                       QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kLianLiVendorId)
            continue;
        const auto *prod = findProduct(entry.productId);
        if (!prod)
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 0cf2:%1 and replug or reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath)) {
            diagnostics.append({
                QStringLiteral("warning"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Could not open %1").arg(entry.devPath),
                QStringLiteral("Check whether another RGB daemon holds exclusive access."),
            });
            continue;
        }

        RgbDeviceInfo info;
        const QString stableKey = entry.serial.isEmpty()
            ? QStringLiteral("0cf2:%1").arg(entry.productId, 4, 16, QChar('0'))
            : entry.serial;
        info.id = QStringLiteral("lianli:%1").arg(stableKey);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("Lian Li");
        info.driver = QStringLiteral("lianli_unihub");
        info.category = DeviceCategory::FanHub;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;
        // Extract firmware version suffix from HID product name if present (e.g. "v1.8").
        if (const int vIdx = entry.name.indexOf("-v"); vIdx >= 0)
            info.firmware = entry.name.mid(vIdx + 1).trimmed();

        for (int ch = 1; ch <= kChannelCount; ++ch) {
            info.zones.append({
                QStringLiteral("ch%1").arg(ch),
                QStringLiteral("Channel %1").arg(ch),
                kMaxFansPerChannel,
                0,
                kMaxFansPerChannel,
                true,
            });
        }

        devices.push_back(std::make_unique<LianLiUniHubDevice>(std::move(hid), std::move(info), entry.productId));
    }
}
