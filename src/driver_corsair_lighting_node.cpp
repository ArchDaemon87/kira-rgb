#include "driver_corsair_lighting_node.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kCorsairVendorId = 0x1B1C;
constexpr size_t kWritePacketSize = 65;
constexpr size_t kReadPacketSize = 17;
constexpr uint8_t kCmdFirmware = 0x02;
constexpr uint8_t kCmdDirect = 0x32;
constexpr uint8_t kCmdCommit = 0x33;
constexpr uint8_t kCmdPortState = 0x38;
constexpr uint8_t kPortStateSoftware = 0x02;
constexpr qint64 kKeepAliveMs = 5000;

struct LnpProduct {
    uint16_t pid;
    const char *name;
    int channels;
    int defaultLedsPerChannel;
    int maxLedsPerChannel;
};

constexpr LnpProduct kProducts[] = {
    {0x0C0B, "Corsair Lighting Node Pro",  2, 40, 204},
    {0x0C10, "Corsair Commander Pro",      2, 40, 204},
    {0x0C1A, "Corsair Lighting Node Core", 1, 48, 204},
    {0x0C15, "Corsair SPEC-OMEGA RGB",     2, 30, 204},
    {0x0C1E, "Corsair LS100 Smart Lighting", 2, 45, 138},
    {0x0C23, "Corsair LT100 Smart Lighting Towers", 1, 54, 108},
};

const LnpProduct *findLnpProduct(uint16_t pid) {
    for (const auto &p : kProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

} // namespace

CorsairLightingNodeDevice::CorsairLightingNodeDevice(HidDevice hid, RgbDeviceInfo info, int channelCount)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_channelCount(channelCount) {}

bool CorsairLightingNodeDevice::writeAndRead(const uint8_t *outBuf, uint8_t *inBuf) {
    if (m_hid.write(outBuf, kWritePacketSize) <= 0)
        return false;
    uint8_t scratch[kReadPacketSize] {};
    m_hid.read(inBuf ? inBuf : scratch, kReadPacketSize, 30);
    return true;
}

bool CorsairLightingNodeDevice::sendPortState(uint8_t channel, uint8_t state) {
    uint8_t buf[kWritePacketSize] {};
    buf[0] = 0x00;
    buf[1] = kCmdPortState;
    buf[2] = channel;
    buf[3] = state;
    return writeAndRead(buf);
}

bool CorsairLightingNodeDevice::sendDirectChunk(uint8_t channel, uint8_t start, uint8_t count,
                                                uint8_t colorCh, const uint8_t *data) {
    uint8_t buf[kWritePacketSize] {};
    buf[0] = 0x00;
    buf[1] = kCmdDirect;
    buf[2] = channel;
    buf[3] = start;
    buf[4] = count;
    buf[5] = colorCh;
    std::memcpy(&buf[6], data, count);
    return writeAndRead(buf);
}

bool CorsairLightingNodeDevice::sendCommit() {
    uint8_t buf[kWritePacketSize] {};
    buf[0] = 0x00;
    buf[1] = kCmdCommit;
    buf[2] = 0xFF;
    const bool ok = writeAndRead(buf);
    if (ok)
        m_lastCommitTimer.restart();
    return ok;
}

bool CorsairLightingNodeDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    int cursor = 0;
    bool ok = true;
    for (int ch = 0; ch < m_info.zones.size() && ch < m_channelCount; ++ch) {
        const int count = m_info.zones[ch].ledCount;
        if (count <= 0)
            continue;
        if (!sendPortState(static_cast<uint8_t>(ch), kPortStateSoftware))
            ok = false;

        int offset = 0;
        while (offset < count) {
            const uint8_t batch = static_cast<uint8_t>(std::min(50, count - offset));
            uint8_t rBuf[50] {};
            uint8_t gBuf[50] {};
            uint8_t bBuf[50] {};
            for (int i = 0; i < batch; ++i) {
                const RgbColor c = (cursor < colors.size()) ? colors[cursor] : RgbColor{0, 0, 0};
                ++cursor;
                rBuf[i] = c.r;
                gBuf[i] = c.g;
                bBuf[i] = c.b;
            }
            if (!sendDirectChunk(static_cast<uint8_t>(ch), static_cast<uint8_t>(offset), batch, 0x00, rBuf)
                || !sendDirectChunk(static_cast<uint8_t>(ch), static_cast<uint8_t>(offset), batch, 0x01, gBuf)
                || !sendDirectChunk(static_cast<uint8_t>(ch), static_cast<uint8_t>(offset), batch, 0x02, bBuf)) {
                ok = false;
            }
            offset += batch;
        }
    }

    if (!sendCommit())
        ok = false;

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void CorsairLightingNodeDevice::keepAlive() {
    if (!m_hid.isOpen())
        return;
    // Corsair Lighting Node controllers revert to hardware rainbow after 20s without a commit.
    if (!m_lastCommitTimer.isValid() || m_lastCommitTimer.elapsed() >= kKeepAliveMs)
        sendCommit();
}

void scanCorsairLightingNodeDevices(const QVector<HidDeviceEntry> &hidEntries,
                                    std::vector<std::unique_ptr<RgbDevice>> &devices,
                                    QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kCorsairVendorId)
            continue;
        const auto *prod = findLnpProduct(entry.productId);
        if (!prod)
            continue;
        if (entry.interfaceNumber != 0 && entry.interfaceNumber != -1)
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 1b1c:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        // Read firmware version (0x02).
        uint8_t fwReq[kWritePacketSize] {};
        fwReq[1] = kCmdFirmware;
        QString fw;
        if (hid.write(fwReq, sizeof(fwReq)) > 0) {
            uint8_t fwResp[kReadPacketSize] {};
            if (hid.read(fwResp, sizeof(fwResp), 80) >= 4)
                fw = QStringLiteral("%1.%2.%3").arg(fwResp[1]).arg(fwResp[2]).arg(fwResp[3]);
        }

        RgbDeviceInfo info;
        const QString stableKey = entry.serial.isEmpty()
            ? QStringLiteral("1b1c:%1").arg(entry.productId, 4, 16, QChar('0'))
            : entry.serial;
        info.id = QStringLiteral("corsair_lnp:%1").arg(stableKey);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("Corsair");
        info.driver = QStringLiteral("corsair_lighting_node");
        info.category = DeviceCategory::FanHub;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;
        info.firmware = fw;
        for (int ch = 1; ch <= prod->channels; ++ch) {
            info.zones.append({
                QStringLiteral("ch%1").arg(ch),
                QStringLiteral("LED Channel %1").arg(ch),
                prod->defaultLedsPerChannel,
                0,
                prod->maxLedsPerChannel,
                true,
            });
        }

        devices.push_back(std::make_unique<CorsairLightingNodeDevice>(std::move(hid), std::move(info), prod->channels));
    }
}
