#include "driver_asrock_polychrome.h"

#include <QFile>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr uint16_t kAsrockVendorId = 0x26CE;
constexpr uint16_t kAsrockPolychromePid = 0x01A2;
constexpr uint8_t kCmdSetZone = 0x10;
constexpr uint8_t kCmdReadHeader = 0x14;
constexpr uint8_t kCmdWriteHeader = 0x15;
constexpr uint8_t kCmdInitialChunk = 0xE3;
constexpr uint8_t kCmdSendChunk = 0xE4;

const char *const kZoneNames[8] = {
    "RGB LED 1 Header",
    "RGB LED 2 Header",
    "Addressable Header 1",
    "Addressable Header 2",
    "PCH",
    "IO Cover",
    "PCB",
    "Addressable Header 3",
};

QString readDmiBoardName() {
    QFile f("/sys/class/dmi/id/board_name");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

} // namespace

AsrockPolychromeUsbDevice::AsrockPolychromeUsbDevice(HidDevice hid, RgbDeviceInfo info, QVector<bool> rgSwap)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_rgSwap(std::move(rgSwap)) {}

bool AsrockPolychromeUsbDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_rgSwapCleared) {
        // Clear hardware RG-swap mask so direct mode updates do not flash.
        uint8_t cfg[65] {};
        cfg[1] = kCmdWriteHeader;
        cfg[3] = 0x04; // RGSwap config header
        cfg[4] = 0x00;
        m_hid.write(cfg, sizeof(cfg));
        uint8_t resp[64] {};
        m_hid.read(resp, sizeof(resp), 100);
        m_rgSwapCleared = true;
    }

    std::vector<uint8_t> combined;
    int cursor = 0;
    int maxTotal = 0;
    for (int z = 0; z < m_info.zones.size(); ++z) {
        const bool swap = (z < m_rgSwap.size()) && m_rgSwap[z];
        const int count = m_info.zones[z].ledCount;
        for (int i = 0; i < count; ++i) {
            const RgbColor c = (cursor < colors.size()) ? colors[cursor] : RgbColor{0, 0, 0};
            ++cursor;
            if (swap) {
                combined.push_back(c.r);
                combined.push_back(c.g);
            } else {
                combined.push_back(c.g);
                combined.push_back(c.r);
            }
            combined.push_back(c.b);
        }
        maxTotal += m_info.zones[z].maxLeds;
    }
    if (combined.size() < static_cast<size_t>((maxTotal + 8) * 3))
        combined.resize(static_cast<size_t>((maxTotal + 8) * 3), 0);

    size_t byteIdx = 0;
    bool first = true;
    while (byteIdx < combined.size()) {
        uint8_t buf[65] {};
        buf[1] = kCmdSetZone;
        buf[3] = 0xFF;
        buf[4] = first ? kCmdInitialChunk : kCmdSendChunk;
        if (first)
            buf[7] = 0xFF;
        buf[0x40] = 0x65;

        const size_t startOff = first ? 9 : 5;
        const size_t cap = first ? 54 : 57;
        const size_t copyLen = std::min(cap, combined.size() - byteIdx);
        std::memcpy(&buf[startOff], &combined[byteIdx], copyLen);
        byteIdx += copyLen;
        first = false;

        if (m_hid.write(buf, sizeof(buf)) <= 0)
            return false;
        uint8_t resp[64] {};
        m_hid.read(resp, sizeof(resp), 100);
    }

    if (!colors.isEmpty())
        m_info.previewColor = colors.first();
    return true;
}

void scanAsrockPolychromeDevices(const QVector<HidDeviceEntry> &hidEntries,
                                 std::vector<std::unique_ptr<RgbDevice>> &devices,
                                 QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kAsrockVendorId || entry.productId != kAsrockPolychromePid)
            continue;

        const QString board = readDmiBoardName();
        const QString name = board.isEmpty()
            ? QStringLiteral("ASRock Polychrome USB")
            : QStringLiteral("ASRock %1").arg(board);

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                name,
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 26ce:01a2 and reload udev."),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        // Query Polychrome zone configuration table (0x14, header 0x02).
        uint8_t req[65] {};
        req[1] = kCmdReadHeader;
        req[3] = 0x02;
        uint8_t table[64] {};
        bool gotTable = false;
        if (hid.write(req, sizeof(req)) > 0 && hid.read(table, sizeof(table), 200) >= 16)
            gotTable = true;

        RgbDeviceInfo info;
        info.id = QStringLiteral("asrock_polychrome:26ce:01a2");
        info.name = name;
        info.vendor = QStringLiteral("ASRock");
        info.driver = QStringLiteral("asrock_polychrome_usb");
        info.category = DeviceCategory::Motherboard;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;

        QVector<bool> rgSwap;
        if (gotTable) {
            const uint8_t availMask = table[13]; // configtable[9] offset +4 in reply
            const uint8_t swapMask = table[12];  // configtable[8] offset +4 in reply
            for (int z = 0; z < 8; ++z) {
                const uint8_t leds = table[4 + z];
                if (leds == 0x1E || ((availMask >> z) & 1) == 0)
                    continue;
                const bool addressable = (z == 2 || z == 3 || z == 7);
                const int count = std::max<int>(1, leds);
                info.zones.append({
                    QStringLiteral("zone%1").arg(z),
                    QString::fromLatin1(kZoneNames[z]),
                    count,
                    addressable ? 0 : count,
                    addressable ? 100 : count,
                    addressable,
                });
                rgSwap.append(((swapMask >> z) & 1) != 0);
            }
        }

        if (info.zones.isEmpty()) {
            info.zones.append({QStringLiteral("rgb1"), QStringLiteral("RGB LED 1 Header"), 1, 1, 1, false});
            info.zones.append({QStringLiteral("argb1"), QStringLiteral("Addressable Header 1"), 40, 0, 100, true});
            rgSwap = {false, false};
        }

        devices.push_back(std::make_unique<AsrockPolychromeUsbDevice>(std::move(hid), std::move(info), std::move(rgSwap)));
    }
}
