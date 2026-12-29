#include "driver_logitech_hidpp.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kLogitechVendorId = 0x046D;
constexpr uint16_t kFeatureColorLedEffects = 0x8070;
constexpr uint16_t kFeatureRgbEffects = 0x8071;
constexpr uint8_t kSwId = 0x0A;

struct LogitechProduct {
    uint16_t pid;
    const char *name;
    int fallbackZones;
};

constexpr LogitechProduct kProducts[] = {
    {0xC080, "Logitech G303 Daedalus Apex",         2},
    {0xC082, "Logitech G403 Wireless (Wired)",       2},
    {0xC083, "Logitech G403 Prodigy",                2},
    {0xC084, "Logitech G203 Prodigy",                1},
    {0xC085, "Logitech G Pro Gaming Mouse",          1},
    {0xC087, "Logitech G703 Wireless (Wired)",       2},
    {0xC088, "Logitech G Pro Wireless (Wired)",      2},
    {0xC08B, "Logitech G502 HERO",                   2},
    {0xC08C, "Logitech G Pro HERO",                  1},
    {0xC08D, "Logitech G502 LIGHTSPEED (Wired)",     2},
    {0xC08F, "Logitech G403 HERO",                   2},
    {0xC090, "Logitech G703 HERO (Wired)",           2},
    {0xC092, "Logitech G203 LIGHTSYNC",              3},
    {0xC093, "Logitech G502 HERO SE",                2},
    {0xC094, "Logitech G Pro X Superlight",          1},
    {0xC09D, "Logitech G203 LIGHTSYNC",              3},
    {0xC332, "Logitech G502 Proteus Spectrum",       2},
    {0xC336, "Logitech G213 Prodigy",                5},
    {0xC33C, "Logitech G513 Carbon",                 1},
    {0xC33F, "Logitech G815 LIGHTSYNC",              1},
    {0xC343, "Logitech G915 LIGHTSPEED (Wired)",     1},
    {0x0A5C, "Logitech G633 Gaming Headset",         2},
    {0x0A89, "Logitech G635 Gaming Headset",         2},
    {0x0AB5, "Logitech G733 Gaming Headset",         2},
    {0x0AFE, "Logitech G733 Gaming Headset",         2},
    {0x0A78, "Logitech G560 LIGHTSYNC Speakers",     4},
};

const LogitechProduct *findLogitechProduct(uint16_t pid) {
    for (const auto &p : kProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

// Queries HID++ 2.0 IRoot (feature 0x00, function 0x00) for a 16-bit feature ID.
int queryHidppFeatureIndex(HidDevice &hid, uint8_t devIndex, uint16_t featureId) {
    uint8_t req[20] {};
    req[0] = 0x11; // Long HID++ 2.0 report
    req[1] = devIndex;
    req[2] = 0x00; // IRoot feature index
    req[3] = kSwId; // Function 0 (getFeature) | swId
    req[4] = static_cast<uint8_t>((featureId >> 8) & 0xFF);
    req[5] = static_cast<uint8_t>(featureId & 0xFF);

    hid.flushInput();
    if (hid.write(req, sizeof(req)) <= 0)
        return 0;

    uint8_t resp[20] {};
    for (int attempt = 0; attempt < 5; ++attempt) {
        const int n = hid.read(resp, sizeof(resp), 120);
        if (n < 7)
            return 0;
        if ((resp[0] == 0x11 || resp[0] == 0x10) && resp[1] == devIndex && resp[2] == 0x00 && (resp[3] & 0x0F) == kSwId) {
            return resp[4];
        }
    }
    return 0;
}

int queryHidppZoneCount(HidDevice &hid, uint8_t devIndex, uint8_t featureIndex) {
    uint8_t req[20] {};
    req[0] = 0x11;
    req[1] = devIndex;
    req[2] = featureIndex;
    req[3] = 0x00 | kSwId; // getInfo / getCount
    hid.flushInput();
    if (hid.write(req, sizeof(req)) <= 0)
        return 0;

    uint8_t resp[20] {};
    for (int attempt = 0; attempt < 4; ++attempt) {
        const int n = hid.read(resp, sizeof(resp), 100);
        if (n < 7)
            return 0;
        if ((resp[0] == 0x11 || resp[0] == 0x10) && resp[1] == devIndex && resp[2] == featureIndex) {
            const int count = resp[4];
            if (count >= 1 && count <= 16)
                return count;
            return 0;
        }
    }
    return 0;
}

} // namespace

LogitechHidppDevice::LogitechHidppDevice(HidDevice hid, RgbDeviceInfo info, uint8_t devIndex,
                                         uint8_t featureIndex, uint16_t featureId, int zoneCount)
    : m_hid(std::move(hid))
    , m_info(std::move(info))
    , m_devIndex(devIndex)
    , m_featureIndex(featureIndex)
    , m_featureId(featureId)
    , m_zoneCount(std::max(1, zoneCount)) {}

bool LogitechHidppDevice::enableSoftwareControl() {
    // Request non-persistent software control so onboard flash is never worn during effects.
    uint8_t cmd[20] {};
    cmd[0] = 0x11;
    cmd[1] = m_devIndex;
    cmd[2] = m_featureIndex;
    cmd[3] = (m_featureId == kFeatureRgbEffects) ? 0x7A : 0x8A;
    cmd[4] = 0x01; // Software control enabled
    cmd[5] = 0x01;
    cmd[6] = 0x03; // Disable flash persistence
    if (m_hid.write(cmd, sizeof(cmd)) <= 0)
        return false;
    uint8_t resp[20] {};
    m_hid.read(resp, sizeof(resp), 50);
    return true;
}

bool LogitechHidppDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    if (!m_directInitialized) {
        enableSoftwareControl();
        m_directInitialized = true;
    }

    const uint8_t setFunc = (m_featureId == kFeatureRgbEffects) ? 0x1A : 0x3A;
    bool ok = true;
    for (int z = 0; z < m_zoneCount; ++z) {
        const RgbColor c = (z < colors.size()) ? colors[z] : (colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first());
        uint8_t buf[20] {};
        buf[0] = 0x11;
        buf[1] = m_devIndex;
        buf[2] = m_featureIndex;
        buf[3] = setFunc;
        buf[4] = static_cast<uint8_t>(z);
        buf[5] = 0x01; // Static fixed color mode
        buf[6] = c.r;
        buf[7] = c.g;
        buf[8] = c.b;
        buf[9] = 0x02; // Volatile / immediate apply

        if (m_hid.write(buf, sizeof(buf)) <= 0) {
            ok = false;
            continue;
        }
        uint8_t resp[20] {};
        m_hid.read(resp, sizeof(resp), 40);
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanLogitechHidppDevices(const QVector<HidDeviceEntry> &hidEntries,
                              std::vector<std::unique_ptr<RgbDevice>> &devices,
                              QVector<HardwareDiagnostic> &diagnostics) {
    QVector<QString> seenKeys;
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kLogitechVendorId)
            continue;
        const auto *prod = findLogitechProduct(entry.productId);
        if (!prod)
            continue;
        // HID++ 2.0 long reports live on vendor-defined usage page 0xFF00 (usage 0x02).
        if (entry.usagePage != 0xFF00 && entry.interfaceNumber != 1)
            continue;

        const QString key = QStringLiteral("046d:%1:%2")
                                .arg(entry.productId, 4, 16, QChar('0'))
                                .arg(entry.serial);
        if (seenKeys.contains(key))
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 046d:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            seenKeys.append(key);
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        uint16_t featId = kFeatureRgbEffects;
        int featIdx = queryHidppFeatureIndex(hid, 0xFF, kFeatureRgbEffects);
        if (featIdx <= 0) {
            featId = kFeatureColorLedEffects;
            featIdx = queryHidppFeatureIndex(hid, 0xFF, kFeatureColorLedEffects);
        }
        if (featIdx <= 0)
            continue;

        seenKeys.append(key);
        int zones = queryHidppZoneCount(hid, 0xFF, static_cast<uint8_t>(featIdx));
        if (zones <= 0)
            zones = prod->fallbackZones;

        RgbDeviceInfo info;
        info.id = QStringLiteral("logitech_hidpp:%1").arg(key);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("Logitech");
        info.driver = QStringLiteral("logitech_hidpp");
        info.category = DeviceCategory::Peripheral;
        info.transport = QStringLiteral("USB HID++ 2.0");
        info.location = entry.devPath;
        info.serial = entry.serial;
        info.zones.append({QStringLiteral("zones"), QStringLiteral("LIGHTSYNC Zones"), zones, zones, zones, false});

        devices.push_back(std::make_unique<LogitechHidppDevice>(
            std::move(hid), std::move(info), 0xFF, static_cast<uint8_t>(featIdx), featId, zones));
    }
}
