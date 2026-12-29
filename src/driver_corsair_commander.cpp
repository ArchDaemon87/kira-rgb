#include "driver_corsair_commander.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kCorsairVendorId = 0x1B1C;
constexpr size_t kReportLen = 96;
constexpr size_t kWriteBufLen = kReportLen + 1; // Leading report ID 0x00
constexpr int kMaxLedsPerFanPort = 34;
constexpr int kDefaultPumpLeds = 29;
constexpr int kFanPortCount = 6;
constexpr qint64 kKeepAliveMs = 25000; // Refresh well before 60s firmware timeout

struct CommanderProduct {
    uint16_t pid;
    const char *name;
    bool hasPump;
    bool isXt;
};

constexpr CommanderProduct kProducts[] = {
    {0x0C1C, "Corsair Commander Core", true, false},
    {0x0C2A, "Corsair Commander Core XT", false, true},
    {0x0C32, "Corsair Commander ST", true, false},
};

const CommanderProduct *findProduct(uint16_t pid) {
    for (const auto &p : kProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

uint16_t readU16LE(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

} // namespace

CorsairCommanderCoreDevice::CorsairCommanderCoreDevice(HidDevice hid, RgbDeviceInfo info, bool hasPump, bool isXt)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_hasPump(hasPump), m_isXt(isXt) {
    detectZones();
}

CorsairCommanderCoreDevice::~CorsairCommanderCoreDevice() {
    // Leave current LEDs intact; hardware remains responsive.
}

bool CorsairCommanderCoreDevice::sendCommand(const uint8_t *cmd, size_t cmdLen,
                                             const uint8_t *payload, size_t payloadLen,
                                             uint8_t *responseOut) {
    if (!m_hid.isOpen())
        return false;

    uint8_t out[kWriteBufLen] {};
    out[0] = 0x00;
    out[1] = 0x08;
    const size_t copyCmd = std::min(cmdLen, kWriteBufLen - 2);
    std::memcpy(&out[2], cmd, copyCmd);
    if (payload && payloadLen > 0) {
        const size_t avail = kWriteBufLen - 2 - copyCmd;
        std::memcpy(&out[2 + copyCmd], payload, std::min(payloadLen, avail));
    }

    m_hid.flushInput();
    if (m_hid.write(out, sizeof(out)) <= 0)
        return false;

    uint8_t resp[kReportLen] {};
    for (int attempt = 0; attempt < 6; ++attempt) {
        const int n = m_hid.read(resp, sizeof(resp), 250);
        if (n <= 0)
            return false;
        if (resp[0] == 0x00 && resp[1] == cmd[0]) {
            if (responseOut)
                std::memcpy(responseOut, resp, sizeof(resp));
            return true;
        }
    }
    return false;
}

bool CorsairCommanderCoreDevice::enterSoftwareMode() {
    static constexpr uint8_t kWake[] = {0x01, 0x03, 0x00, 0x02};
    m_inSoftwareMode = sendCommand(kWake, sizeof(kWake));
    return m_inSoftwareMode;
}

bool CorsairCommanderCoreDevice::readEndpoint(uint8_t endpoint, QByteArray &out) {
    const uint8_t openCmd[] = {0x0D, 0x00, endpoint};
    if (!sendCommand(openCmd, sizeof(openCmd)))
        return false;

    uint8_t r1[kReportLen] {};
    uint8_t r2[kReportLen] {};
    uint8_t r3[kReportLen] {};
    static constexpr uint8_t kRead1[] = {0x08, 0x00, 0x01};
    static constexpr uint8_t kRead2[] = {0x08, 0x00, 0x02};
    static constexpr uint8_t kRead3[] = {0x08, 0x00, 0x03};
    static constexpr uint8_t kClose[] = {0x05, 0x01, 0x00};

    const bool ok1 = sendCommand(kRead1, sizeof(kRead1), nullptr, 0, r1);
    const bool ok2 = ok1 && sendCommand(kRead2, sizeof(kRead2), nullptr, 0, r2);
    const bool ok3 = ok2 && sendCommand(kRead3, sizeof(kRead3), nullptr, 0, r3);
    sendCommand(kClose, sizeof(kClose));

    if (!ok3)
        return false;

    out.clear();
    out.append(reinterpret_cast<const char *>(&r1[3]), static_cast<int>(kReportLen - 3));
    out.append(reinterpret_cast<const char *>(&r2[3]), static_cast<int>(kReportLen - 3));
    out.append(reinterpret_cast<const char *>(&r3[3]), static_cast<int>(kReportLen - 3));
    return true;
}

bool CorsairCommanderCoreDevice::writeEndpoint(uint8_t endpoint, const uint8_t dataType[2],
                                               const uint8_t *data, size_t len) {
    const uint8_t openCmd[] = {0x0D, 0x00, endpoint};
    if (!sendCommand(openCmd, sizeof(openCmd)))
        return false;

    static constexpr uint8_t kWriteFirst[] = {0x06, 0x00};
    static constexpr uint8_t kWriteMore[] = {0x07, 0x00};
    static constexpr uint8_t kClose[] = {0x05, 0x01, 0x00};

    // First packet carries 4-byte LE (len + 2) + 2-byte dataType + up to 86 bytes payload.
    const size_t firstMax = kReportLen - 10; // 86 bytes
    const size_t firstChunk = std::min(len, firstMax);
    QByteArray firstPayload;
    firstPayload.resize(static_cast<int>(6 + firstChunk));
    const uint16_t totalPayload = static_cast<uint16_t>(len + 2);
    firstPayload[0] = static_cast<char>(totalPayload & 0xFF);
    firstPayload[1] = static_cast<char>((totalPayload >> 8) & 0xFF);
    firstPayload[2] = 0;
    firstPayload[3] = 0;
    firstPayload[4] = static_cast<char>(dataType[0]);
    firstPayload[5] = static_cast<char>(dataType[1]);
    if (firstChunk > 0)
        std::memcpy(firstPayload.data() + 6, data, firstChunk);

    bool ok = sendCommand(kWriteFirst, sizeof(kWriteFirst),
                          reinterpret_cast<const uint8_t *>(firstPayload.constData()),
                          static_cast<size_t>(firstPayload.size()));

    size_t offset = firstChunk;
    const size_t contMax = kReportLen - 4; // 92 bytes per continuation packet
    while (ok && offset < len) {
        const size_t chunk = std::min(len - offset, contMax);
        ok = sendCommand(kWriteMore, sizeof(kWriteMore), data + offset, chunk);
        offset += chunk;
    }

    sendCommand(kClose, sizeof(kClose));
    return ok;
}

void CorsairCommanderCoreDevice::detectZones() {
    enterSoftwareMode();

    // Query firmware version.
    uint8_t fwResp[kReportLen] {};
    static constexpr uint8_t kGetFw[] = {0x02, 0x13};
    if (sendCommand(kGetFw, sizeof(kGetFw), nullptr, 0, fwResp)) {
        m_info.firmware = QStringLiteral("%1.%2.%3").arg(fwResp[3]).arg(fwResp[4]).arg(fwResp[5]);
    }

    // Query connected LED counts per channel (mode 0x20, data type 0x0F 0x00).
    QByteArray ledBlob;
    QVector<int> detectedCounts;
    if (readEndpoint(0x20, ledBlob) && ledBlob.size() >= 3
        && static_cast<uint8_t>(ledBlob[0]) == 0x0F
        && static_cast<uint8_t>(ledBlob[1]) == 0x00) {
        const int numDevs = static_cast<uint8_t>(ledBlob[2]);
        for (int i = 0; i < numDevs && (3 + (i + 1) * 4) <= ledBlob.size(); ++i) {
            const auto *p = reinterpret_cast<const uint8_t *>(ledBlob.constData()) + 3 + i * 4;
            const bool connected = (readU16LE(p) == 2);
            const int count = readU16LE(p + 2);
            detectedCounts.append(connected ? count : 0);
        }
    }

    m_info.zones.clear();
    if (m_hasPump) {
        const int pumpCount = (!detectedCounts.isEmpty() && detectedCounts[0] > 0)
            ? detectedCounts[0]
            : kDefaultPumpLeds;
        m_info.zones.append({
            QStringLiteral("pump"),
            QStringLiteral("AIO Pump"),
            pumpCount,
            pumpCount,
            pumpCount,
            false,
        });
    }

    const int fanOffset = m_hasPump ? 1 : 0;
    for (int f = 0; f < kFanPortCount; ++f) {
        int count = kMaxLedsPerFanPort;
        if (fanOffset + f < detectedCounts.size()) {
            const int hw = detectedCounts[fanOffset + f];
            count = (hw > 0) ? qBound(0, hw, kMaxLedsPerFanPort) : kMaxLedsPerFanPort;
        }
        m_info.zones.append({
            QStringLiteral("fan%1").arg(f + 1),
            QStringLiteral("Fan Header %1").arg(f + 1),
            count,
            0,
            kMaxLedsPerFanPort,
            true,
        });
    }
}

bool CorsairCommanderCoreDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_inSoftwareMode)
        enterSoftwareMode();

    // Commander Core expects a fixed-stride RGB buffer:
    //   [pumpLeds * 3 bytes] followed by [6 fan ports * 34 LEDs * 3 bytes] = 699 bytes (0x2BB).
    // Each fan port occupies 102 bytes (0x66) even when fewer LEDs are configured on that port.
    const int pumpLeds = (m_hasPump && !m_info.zones.isEmpty()) ? m_info.zones[0].ledCount : 0;
    const size_t totalBytes = m_isXt ? 0x4C8 : static_cast<size_t>(pumpLeds * 3 + kFanPortCount * kMaxLedsPerFanPort * 3);
    std::vector<uint8_t> buf(totalBytes, 0);

    int colorIdx = 0;
    size_t writePos = 0;
    for (int z = 0; z < m_info.zones.size(); ++z) {
        const int count = m_info.zones[z].ledCount;
        const size_t zoneStart = writePos;
        for (int i = 0; i < count; ++i) {
            const RgbColor c = (colorIdx < colors.size()) ? colors[colorIdx] : RgbColor{0, 0, 0};
            ++colorIdx;
            if (writePos + 3 <= buf.size()) {
                buf[writePos + 0] = c.r;
                buf[writePos + 1] = c.g;
                buf[writePos + 2] = c.b;
            }
            writePos += 3;
        }
        // Advance fan port stride to 34 LEDs (0x66 = 102 bytes) after pump zone.
        if (m_hasPump ? (z >= 1) : true) {
            writePos = zoneStart + static_cast<size_t>(kMaxLedsPerFanPort * 3);
        }
    }

    static constexpr uint8_t kLedDataType[2] = {0x12, 0x00};
    const bool ok = writeEndpoint(0x22, kLedDataType, buf.data(), buf.size());
    if (ok) {
        m_lastColors = colors;
        m_lastWriteTimer.restart();
        if (!colors.isEmpty())
            m_info.previewColor = colors.first();
    }
    return ok;
}

void CorsairCommanderCoreDevice::keepAlive() {
    if (!m_hid.isOpen() || m_lastColors.isEmpty())
        return;
    if (!m_lastWriteTimer.isValid() || m_lastWriteTimer.elapsed() >= kKeepAliveMs) {
        applyColors(m_lastColors);
    }
}

void scanCorsairCommanderDevices(const QVector<HidDeviceEntry> &hidEntries,
                                 std::vector<std::unique_ptr<RgbDevice>> &devices,
                                 QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kCorsairVendorId)
            continue;
        const auto *prod = findProduct(entry.productId);
        if (!prod)
            continue;
        // Commander Core exposes two HID interfaces; control is on interface 0.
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
        if (!hid.open(entry.devPath)) {
            diagnostics.append({
                QStringLiteral("warning"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Could not open %1").arg(entry.devPath),
                QStringLiteral("Check whether another RGB controller is holding the device."),
            });
            continue;
        }

        RgbDeviceInfo info;
        const QString stableKey = entry.serial.isEmpty()
            ? QStringLiteral("1b1c:%1").arg(entry.productId, 4, 16, QChar('0'))
            : entry.serial;
        info.id = QStringLiteral("corsair_commander:%1").arg(stableKey);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("Corsair");
        info.driver = QStringLiteral("corsair_commander_core");
        info.category = DeviceCategory::Cooler;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;

        devices.push_back(std::make_unique<CorsairCommanderCoreDevice>(
            std::move(hid), std::move(info), prod->hasPump, prod->isXt));
    }
}
