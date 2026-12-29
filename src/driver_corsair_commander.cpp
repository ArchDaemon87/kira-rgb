#include "driver_corsair_commander.h"

#include <QThread>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr uint16_t kCorsairVendorId = 0x1B1C;
constexpr int kMaxLedsPerFanPort = 34;
constexpr int kMaxXtStripLeds = 204;
constexpr int kDefaultPumpLeds = 29;
constexpr int kFanPortCount = 6;
constexpr qint64 kKeepAliveMs = 25000;   // Refresh well before 60s firmware watchdog
constexpr qint64 kMinWriteIntervalMs = 33;

struct CommanderProduct {
    uint16_t pid;
    const char *name;
    bool hasPump;
    bool isXt;
    size_t defaultReportLen;
};

constexpr CommanderProduct kProducts[] = {
    {0x0C1C, "Corsair Commander Core", true, false, 96},
    {0x0C2A, "Corsair Commander Core XT", false, true, 384},
    {0x0C32, "Corsair Commander ST", true, false, 64},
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

CorsairCommanderCoreDevice::CorsairCommanderCoreDevice(HidDevice hid, RgbDeviceInfo info,
                                                       bool hasPump, bool isXt, size_t reportLen)
    : m_hid(std::move(hid))
    , m_info(std::move(info))
    , m_hasPump(hasPump)
    , m_isXt(isXt)
    , m_reportLen(reportLen >= 64 ? reportLen : 96) {
    detectZones();
}

CorsairCommanderCoreDevice::~CorsairCommanderCoreDevice() {
    // Do not force-sleep on short CLI runs, so Lights Off / Static remain visible.
}

bool CorsairCommanderCoreDevice::sendCommand(const uint8_t *cmd, size_t cmdLen,
                                             const uint8_t *payload, size_t payloadLen,
                                             QByteArray *responseOut) {
    if (!m_hid.isOpen())
        return false;

    std::vector<uint8_t> out(m_reportLen + 1, 0);
    out[0] = 0x00;
    out[1] = 0x08;
    const size_t copyCmd = std::min(cmdLen, out.size() - 2);
    std::memcpy(&out[2], cmd, copyCmd);
    if (payload && payloadLen > 0) {
        const size_t avail = out.size() - 2 - copyCmd;
        std::memcpy(&out[2 + copyCmd], payload, std::min(payloadLen, avail));
    }

    m_hid.flushInput();
    if (m_hid.write(out.data(), out.size()) <= 0)
        return false;

    std::vector<uint8_t> resp(m_reportLen, 0);
    for (int attempt = 0; attempt < 6; ++attempt) {
        const int n = m_hid.read(resp.data(), resp.size(), 250);
        if (n <= 0)
            return false;
        if (resp[0] == 0x00 && resp[1] == cmd[0]) {
            // Byte 2 is the status code (0x00 = success).
            if (n >= 3 && resp[2] != 0x00)
                return false;
            if (responseOut)
                *responseOut = QByteArray(reinterpret_cast<const char *>(resp.data()), n);
            return true;
        }
    }
    return false;
}

bool CorsairCommanderCoreDevice::initController() {
    // Initialize channel routing via endpoint 0x1E (data type 0x0D 0x00) before software mode.
    static constexpr uint8_t kRouteType[2] = {0x0D, 0x00};
    static constexpr uint8_t kCoreRoute[15] = {
        0x07, 0x01, 0x08, 0x01, 0x06, 0x01, 0x06, 0x01,
        0x06, 0x01, 0x06, 0x01, 0x06, 0x01, 0x06,
    };
    m_controllerInitialized = writeEndpoint(0x1E, kRouteType, kCoreRoute, sizeof(kCoreRoute));
    return m_controllerInitialized;
}

bool CorsairCommanderCoreDevice::enterSoftwareMode() {
    static constexpr uint8_t kWake[] = {0x01, 0x03, 0x00, 0x02};
    m_inSoftwareMode = sendCommand(kWake, sizeof(kWake));
    return m_inSoftwareMode;
}

bool CorsairCommanderCoreDevice::readEndpoint(uint8_t endpoint, QByteArray &out) {
    static constexpr uint8_t kRead[] = {0x08, 0x00};
    static constexpr uint8_t kClose[] = {0x05, 0x01, 0x00};
    const uint8_t openCmd[] = {0x0D, 0x00, endpoint};
    if (!sendCommand(openCmd, sizeof(openCmd))) {
        // Handle 0x00 may have been left open by an interrupted transfer; close and retry once.
        sendCommand(kClose, sizeof(kClose));
        if (!sendCommand(openCmd, sizeof(openCmd)))
            return false;
    }

    QByteArray resp;
    const bool ok = sendCommand(kRead, sizeof(kRead), nullptr, 0, &resp);
    sendCommand(kClose, sizeof(kClose));

    if (!ok || resp.size() <= 3)
        return false;

    out = resp.mid(3);
    return true;
}

bool CorsairCommanderCoreDevice::writeEndpoint(uint8_t endpoint, const uint8_t dataType[2],
                                               const uint8_t *data, size_t len) {
    static constexpr uint8_t kWriteFirst[] = {0x06, 0x00};
    static constexpr uint8_t kWriteMore[] = {0x07, 0x00};
    static constexpr uint8_t kClose[] = {0x05, 0x01, 0x00};
    const uint8_t openCmd[] = {0x0D, 0x00, endpoint};
    if (!sendCommand(openCmd, sizeof(openCmd))) {
        // Handle 0x00 may have been left open by an interrupted transfer; close and retry once.
        sendCommand(kClose, sizeof(kClose));
        if (!sendCommand(openCmd, sizeof(openCmd)))
            return false;
    }

    // First packet carries 4-byte LE (len + 2) + 2-byte dataType + up to (reportLen - 10) bytes.
    const size_t firstMax = m_reportLen - 10;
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
    const size_t contMax = m_reportLen - 4;
    while (ok && offset < len) {
        const size_t chunk = std::min(len - offset, contMax);
        ok = sendCommand(kWriteMore, sizeof(kWriteMore), data + offset, chunk);
        offset += chunk;
    }

    sendCommand(kClose, sizeof(kClose));
    return ok;
}

void CorsairCommanderCoreDevice::detectZones() {
    // Query firmware version.
    QByteArray fwResp;
    static constexpr uint8_t kGetFw[] = {0x02, 0x13};
    if (sendCommand(kGetFw, sizeof(kGetFw), nullptr, 0, &fwResp) && fwResp.size() >= 6) {
        const uint8_t major = static_cast<uint8_t>(fwResp[3]);
        const uint8_t minor = static_cast<uint8_t>(fwResp[4]);
        const uint8_t patch = static_cast<uint8_t>(fwResp[5]);
        m_info.firmware = QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
        if (!m_isXt && m_hasPump && major == 1 && m_reportLen == 96)
            m_reportLen = 1024;
    }

    initController();
    enterSoftwareMode();

    // Query connected LED counts per port via single-read endpoint 0x20 (data type 0x0F 0x00).
    QByteArray ledBlob;
    QVector<int> detectedCounts;
    const bool readOk = readEndpoint(0x20, ledBlob)
        && ledBlob.size() >= 3
        && static_cast<uint8_t>(ledBlob[0]) == 0x0F
        && static_cast<uint8_t>(ledBlob[1]) == 0x00;

    if (readOk) {
        const int numDevs = static_cast<uint8_t>(ledBlob[2]);
        for (int i = 0; i < numDevs && (3 + (i + 1) * 4) <= ledBlob.size(); ++i) {
            const auto *p = reinterpret_cast<const uint8_t *>(ledBlob.constData()) + 3 + i * 4;
            const int count = readU16LE(p + 2);
            detectedCounts.append(count);
        }
    }

    m_info.zones.clear();
    if (m_hasPump) {
        // Trust 0 when hardware query succeeded (disconnected pump); only fall back to 29 if query failed.
        const int pumpCount = readOk
            ? (!detectedCounts.isEmpty() ? qBound(0, detectedCounts[0], 64) : 0)
            : kDefaultPumpLeds;
        m_info.zones.append({
            QStringLiteral("pump"),
            QStringLiteral("AIO Pump"),
            pumpCount,
            pumpCount,
            pumpCount,
            false,
        });
    } else if (m_isXt) {
        m_info.zones.append({
            QStringLiteral("rgb_strip"),
            QStringLiteral("3-Pin RGB Port"),
            0,
            0,
            kMaxXtStripLeds,
            true,
        });
    }

    const int fanOffset = m_hasPump ? 1 : 0;
    for (int f = 0; f < kFanPortCount; ++f) {
        int count = kMaxLedsPerFanPort;
        if (readOk && fanOffset + f < detectedCounts.size()) {
            count = qBound(0, detectedCounts[fanOffset + f], kMaxLedsPerFanPort);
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

    if (!m_controllerInitialized)
        initController();
    if (!m_inSoftwareMode && !enterSoftwareMode())
        return false;

    if (m_lastWriteTimer.isValid() && m_lastWriteTimer.elapsed() < kMinWriteIntervalMs) {
        QThread::msleep(static_cast<unsigned long>(kMinWriteIntervalMs - m_lastWriteTimer.elapsed()));
    }

    const int zone0Leds = !m_info.zones.isEmpty() ? m_info.zones[0].ledCount : 0;
    const size_t totalBytes = static_cast<size_t>(zone0Leds * 3 + kFanPortCount * kMaxLedsPerFanPort * 3);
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
        // Fan ports (zones 1..6) use a fixed 34-LED (102-byte) stride in hardware RAM.
        if (z >= 1) {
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
    } else {
        // Force a clean software-mode re-handshake on the next frame (e.g. after suspend/resume or HID contention).
        m_inSoftwareMode = false;
        m_controllerInitialized = false;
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

        const size_t reportLen = (entry.outputReportBytes >= 64)
            ? static_cast<size_t>(entry.outputReportBytes)
            : prod->defaultReportLen;

        devices.push_back(std::make_unique<CorsairCommanderCoreDevice>(
            std::move(hid), std::move(info), prod->hasPump, prod->isXt, reportLen));
    }
}
