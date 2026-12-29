#include "driver_lianli.h"

#include <QThread>
#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kLianLiVendorId = 0x0CF2;
constexpr uint16_t kLianLiUniHubSlPid = 0xA100;
constexpr uint16_t kLianLiUniHubAlPid = 0xA101;
constexpr uint16_t kLianLiUniHubSlInfPid = 0xA102;
constexpr uint16_t kLianLiUniHubSlV2Pid = 0xA103;
constexpr uint16_t kLianLiUniHubAlV2Pid = 0xA104;
constexpr uint16_t kLianLiUniHubSlV2v05Pid = 0xA105;
constexpr uint8_t kReportId = 0xE0;
constexpr int kChannelCount = 4;
constexpr int kMaxFansPerChannel = 4;
constexpr int kLedsPerFan = 16;
constexpr int kColorPacketBytes = 2 + (kMaxFansPerChannel * kLedsPerFan * 3); // 194 (0xC2)
constexpr int kCmdPacketBytes = 11;

struct LianLiVariant {
    uint16_t pid;
    const char *name;
    int maxFans;
};

constexpr LianLiVariant kVariants[] = {
    {kLianLiUniHubSlPid,      "Lian Li UNI Hub - SL",          4},
    {kLianLiUniHubAlPid,      "Lian Li UNI Hub - AL",          4},
    {kLianLiUniHubSlInfPid,   "Lian Li UNI Hub - SL Infinity", 4},
    {kLianLiUniHubSlV2Pid,    "Lian Li UNI Hub - SL V2",       6},
    {kLianLiUniHubAlV2Pid,    "Lian Li UNI Hub - AL V2",       6},
    {kLianLiUniHubSlV2v05Pid, "Lian Li UNI Hub - SL V2",       6},
};

const LianLiVariant *findLianLiVariant(uint16_t pid) {
    for (const auto &v : kVariants) {
        if (v.pid == pid)
            return &v;
    }
    return nullptr;
}

} // namespace

LianLiUniHubDevice::LianLiUniHubDevice(HidDevice hid, RgbDeviceInfo info, uint16_t productId)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_productId(productId) {}

bool LianLiUniHubDevice::configureChannels() {
    if (m_productId != kLianLiUniHubSlPid) {
        m_channelsConfigured = true;
        return true;
    }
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
    // Sending all 194 bytes fixes the 8-byte truncation bug that leaves later fans stale.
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

    if (m_productId == kLianLiUniHubSlPid) {
        if (!m_channelsConfigured && !configureChannels())
            return false;

        int cursor = 0;
        bool ok = true;
        for (int ch = 0; ch < m_info.zones.size() && ch < kChannelCount; ++ch) {
            const int count = m_info.zones[ch].ledCount;
            if (count <= 0)
                continue;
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
        if (ok && !colors.isEmpty())
            m_info.previewColor = colors.first();
        return ok;
    }

    // AL / SL-Infinity / SL V2 / AL V2 protocol family (0xE0 transaction ID, R-B-G wire order).
    int cursor = 0;
    bool ok = true;
    for (int ch = 0; ch < m_info.zones.size() && ch < kChannelCount; ++ch) {
        const int fans = m_info.zones[ch].ledCount;
        if (fans <= 0)
            continue;
        QVector<RgbColor> fanColors;
        fanColors.reserve(fans);
        for (int i = 0; i < fans; ++i) {
            fanColors.append(cursor < colors.size() ? colors[cursor] : RgbColor{0, 0, 0});
            ++cursor;
        }

        const auto limitColor = [](RgbColor c) -> RgbColor {
            const int sum = int(c.r) + int(c.g) + int(c.b);
            if (sum > 460) {
                const float scale = 460.0f / float(sum);
                return {static_cast<uint8_t>(c.r * scale),
                        static_cast<uint8_t>(c.g * scale),
                        static_cast<uint8_t>(c.b * scale)};
            }
            return c;
        };

        if (m_productId == kLianLiUniHubAlPid) {
            // AL uses 65-byte start/commit and 146-byte color packets (8 inner + 12 edge LEDs per fan).
            uint8_t startBuf[65] {};
            startBuf[0] = kReportId;
            startBuf[1] = 0x10;
            startBuf[2] = 0x40;
            startBuf[3] = static_cast<uint8_t>(ch + 1);
            startBuf[4] = static_cast<uint8_t>(fans);
            if (m_hid.write(startBuf, sizeof(startBuf)) <= 0) ok = false;
            QThread::msleep(5);

            for (int sub = 0; sub < 2; ++sub) {
                const int ledsPerSub = (sub == 0) ? 8 : 12;
                uint8_t colBuf[146] {};
                colBuf[0] = kReportId;
                colBuf[1] = static_cast<uint8_t>(0x30 + sub + ch * 2);
                for (int f = 0; f < fans && f < 4; ++f) {
                    const RgbColor c = limitColor(fanColors[f]);
                    for (int l = 0; l < ledsPerSub; ++l) {
                        const int off = 2 + (f * ledsPerSub + l) * 3;
                        colBuf[off + 0] = c.r;
                        colBuf[off + 1] = c.b;
                        colBuf[off + 2] = c.g;
                    }
                }
                if (m_hid.write(colBuf, sizeof(colBuf)) <= 0) ok = false;
                QThread::msleep(5);

                uint8_t commitBuf[65] {};
                commitBuf[0] = kReportId;
                commitBuf[1] = static_cast<uint8_t>(0x10 + sub + ch * 2);
                commitBuf[2] = 0x01; // Static
                commitBuf[3] = 0x02;
                commitBuf[4] = 0x00;
                commitBuf[5] = 0x00; // 100% brightness
                if (m_hid.write(commitBuf, sizeof(commitBuf)) <= 0) ok = false;
                QThread::msleep(5);
            }
        } else if (m_productId == kLianLiUniHubSlInfPid) {
            // SL-Infinity uses dual sub-channels per port (fan spinner + side band), 353-byte color report.
            for (int sub = 0; sub < 2; ++sub) {
                const uint8_t hwCh = static_cast<uint8_t>(ch * 2 + sub);
                uint8_t startBuf[65] {};
                startBuf[0] = kReportId;
                startBuf[1] = 0x10;
                startBuf[2] = 0x60;
                startBuf[3] = static_cast<uint8_t>(1 + ch);
                startBuf[4] = static_cast<uint8_t>(std::min(fans, 4));
                if (m_hid.write(startBuf, sizeof(startBuf)) <= 0) ok = false;
                QThread::msleep(5);

                uint8_t colBuf[353] {};
                colBuf[0] = kReportId;
                colBuf[1] = static_cast<uint8_t>(0x30 + hwCh);
                for (int f = 0; f < fans && f < 4; ++f) {
                    const RgbColor c = limitColor(fanColors[f]);
                    for (int l = 0; l < kLedsPerFan; ++l) {
                        const int off = 2 + (f * kLedsPerFan + l) * 3;
                        colBuf[off + 0] = c.r;
                        colBuf[off + 1] = c.b;
                        colBuf[off + 2] = c.g;
                    }
                }
                if (m_hid.write(colBuf, sizeof(colBuf)) <= 0) ok = false;
                QThread::msleep(5);

                uint8_t commitBuf[65] {};
                commitBuf[0] = kReportId;
                commitBuf[1] = static_cast<uint8_t>(0x10 + hwCh);
                commitBuf[2] = 0x01;
                commitBuf[3] = 0x02;
                commitBuf[4] = 0x00;
                commitBuf[5] = 0x00;
                if (m_hid.write(commitBuf, sizeof(commitBuf)) <= 0) ok = false;
                QThread::msleep(5);
            }
        } else {
            // SL V2 / AL V2 use uniform 353-byte start, color, and commit packets (up to 6 fans/channel).
            uint8_t startBuf[353] {};
            startBuf[0] = kReportId;
            startBuf[1] = 0x10;
            startBuf[2] = 0x60;
            startBuf[3] = static_cast<uint8_t>((ch << 4) + std::min(fans, 6));
            if (m_hid.write(startBuf, sizeof(startBuf)) <= 0) ok = false;
            QThread::msleep(5);

            uint8_t colBuf[353] {};
            colBuf[0] = kReportId;
            colBuf[1] = static_cast<uint8_t>(0x30 + ch);
            for (int f = 0; f < fans && f < 6; ++f) {
                const RgbColor c = limitColor(fanColors[f]);
                for (int l = 0; l < kLedsPerFan; ++l) {
                    const int off = 2 + (f * kLedsPerFan + l) * 3;
                    colBuf[off + 0] = c.r;
                    colBuf[off + 1] = c.b;
                    colBuf[off + 2] = c.g;
                }
            }
            if (m_hid.write(colBuf, sizeof(colBuf)) <= 0) ok = false;
            QThread::msleep(5);

            uint8_t commitBuf[353] {};
            commitBuf[0] = kReportId;
            commitBuf[1] = static_cast<uint8_t>(0x10 + ch);
            commitBuf[2] = 0x01;
            commitBuf[3] = 0x02;
            commitBuf[4] = 0x00;
            commitBuf[5] = 0x00;
            if (m_hid.write(commitBuf, sizeof(commitBuf)) <= 0) ok = false;
            QThread::msleep(5);
        }
    }

    if (ok && !colors.isEmpty())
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
        const auto *variant = findLianLiVariant(entry.productId);
        if (!variant)
            continue;
        if (entry.usagePage != 0 && (entry.usagePage != 0xFF72 || entry.usage != 0xA1))
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(variant->name),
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
                QString::fromLatin1(variant->name),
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
        info.name = QString::fromLatin1(variant->name);
        info.vendor = QStringLiteral("Lian Li");
        info.driver = QStringLiteral("lianli_unihub");
        info.category = DeviceCategory::FanHub;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;
        if (const int vIdx = entry.name.indexOf("-v"); vIdx >= 0)
            info.firmware = entry.name.mid(vIdx + 1).trimmed();

        for (int ch = 1; ch <= kChannelCount; ++ch) {
            info.zones.append({
                QStringLiteral("ch%1").arg(ch),
                QStringLiteral("Channel %1").arg(ch),
                variant->maxFans,
                0,
                variant->maxFans,
                true,
            });
        }

        devices.push_back(std::make_unique<LianLiUniHubDevice>(std::move(hid), std::move(info), entry.productId));
    }
}
