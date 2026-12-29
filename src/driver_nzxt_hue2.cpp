#include "driver_nzxt_hue2.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr uint16_t kNzxtVendorId = 0x1E71;

struct NzxtProduct {
    uint16_t pid;
    const char *name;
    DeviceCategory category;
    int channels;
    int packetSize;
};

constexpr NzxtProduct kProducts[] = {
    {0x2001, "NZXT Hue 2",                    DeviceCategory::FanHub,      4, 64},
    {0x2002, "NZXT Hue 2 Ambient",            DeviceCategory::FanHub,      2, 64},
    {0x2005, "NZXT Motherboard RGB",          DeviceCategory::Motherboard, 2, 64},
    {0x2006, "NZXT Smart Device V2",          DeviceCategory::FanHub,      2, 64},
    {0x2007, "NZXT Kraken X3",                DeviceCategory::Cooler,      3, 64},
    {0x2009, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      2, 64},
    {0x200B, "NZXT Motherboard RGB",          DeviceCategory::Motherboard, 2, 64},
    {0x200D, "NZXT Smart Device V2",          DeviceCategory::FanHub,      2, 64},
    {0x200E, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      2, 64},
    {0x200F, "NZXT Smart Device V2",          DeviceCategory::FanHub,      2, 64},
    {0x2010, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      2, 64},
    {0x2011, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
    {0x2012, "NZXT RGB Controller",           DeviceCategory::FanHub,      3, 64},
    {0x2014, "NZXT Kraken X3 RGB",            DeviceCategory::Cooler,      3, 64},
    {0x2019, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
    {0x201B, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
    {0x201F, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
    {0x2020, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
    {0x2021, "NZXT RGB Controller",           DeviceCategory::FanHub,      3, 64},
    {0x2022, "NZXT RGB & Fan Controller",     DeviceCategory::FanHub,      6, 64},
};

const NzxtProduct *findNzxtProduct(uint16_t pid) {
    for (const auto &p : kProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

int ledsForAccessoryId(uint8_t devId) {
    switch (devId) {
    case 0x01: return 10; // Hue+ Strip
    case 0x02: return 8;  // Aer RGB 1
    case 0x04: return 10; // Hue 2 Strip 300mm
    case 0x05: return 8;  // Hue 2 Strip 250mm
    case 0x06: return 6;  // Hue 2 Strip 200mm
    case 0x08: return 18; // Hue 2 Cable Comb
    case 0x09: return 15; // Hue 2 Underglow 300mm
    case 0x0A: return 10; // Hue 2 Underglow 200mm
    case 0x0B: return 8;  // Aer RGB 2 120mm
    case 0x0C: return 8;  // Aer RGB 2 140mm
    case 0x10: return 1;  // Kraken X3 Logo
    case 0x11: return 8;  // Kraken X3 Ring
    case 0x13: return 18; // F120 RGB
    case 0x14: return 18; // F140 RGB
    case 0x15: return 8;  // F120/F140 RGB Core
    case 0x16: return 20; // F120 RGB Duo
    case 0x17: return 20; // F140 RGB Duo
    default:   return 0;
    }
}

} // namespace

NzxtHue2Device::NzxtHue2Device(HidDevice hid, RgbDeviceInfo info, int packetSize)
    : m_hid(std::move(hid)), m_info(std::move(info)), m_packetSize(packetSize) {}

bool NzxtHue2Device::sendDirectChunk(uint8_t channel, uint8_t group, const RgbColor *colors, int count) {
    std::vector<uint8_t> buf(static_cast<size_t>(m_packetSize), 0);
    buf[0] = 0x22;
    buf[1] = static_cast<uint8_t>(0x10 + group);
    buf[2] = static_cast<uint8_t>(1u << channel);
    buf[3] = 0x00;
    for (int i = 0; i < count && (4 + i * 3 + 2) < m_packetSize; ++i) {
        // NZXT Hue 2 direct streaming uses GRB byte order.
        buf[static_cast<size_t>(4 + i * 3 + 0)] = colors[i].g;
        buf[static_cast<size_t>(4 + i * 3 + 1)] = colors[i].r;
        buf[static_cast<size_t>(4 + i * 3 + 2)] = colors[i].b;
    }
    return m_hid.write(buf.data(), buf.size()) > 0;
}

bool NzxtHue2Device::sendApply(uint8_t channel) {
    std::vector<uint8_t> buf(static_cast<size_t>(m_packetSize), 0);
    buf[0] = 0x22;
    buf[1] = 0xA0;
    buf[2] = static_cast<uint8_t>(1u << channel);
    buf[3] = 0x00;
    buf[4] = 0x01;
    buf[5] = 0x00;
    buf[6] = 0x00;
    buf[7] = 0x28;
    buf[10] = 0x80;
    buf[12] = 0x32;
    buf[15] = 0x01;
    return m_hid.write(buf.data(), buf.size()) > 0;
}

bool NzxtHue2Device::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    int cursor = 0;
    bool ok = true;
    for (int ch = 0; ch < m_info.zones.size(); ++ch) {
        const int count = std::min(40, m_info.zones[ch].ledCount);
        if (count <= 0)
            continue;

        QVector<RgbColor> chColors;
        chColors.reserve(count);
        for (int i = 0; i < count; ++i) {
            chColors.append(cursor < colors.size() ? colors[cursor] : RgbColor{0, 0, 0});
            ++cursor;
        }

        const int first = std::min(20, count);
        if (!sendDirectChunk(static_cast<uint8_t>(ch), 0, chColors.constData(), first))
            ok = false;
        if (count > 20) {
            if (!sendDirectChunk(static_cast<uint8_t>(ch), 1, chColors.constData() + 20, count - 20))
                ok = false;
        }
        if (!sendApply(static_cast<uint8_t>(ch)))
            ok = false;
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanNzxtHue2Devices(const QVector<HidDeviceEntry> &hidEntries,
                         std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kNzxtVendorId)
            continue;
        const auto *prod = findNzxtProduct(entry.productId);
        if (!prod)
            continue;
        if (entry.interfaceNumber != 0 && entry.interfaceNumber != -1)
            continue;

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 1e71:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        // Query connected accessories per channel (0x20 0x03 -> 0x21 0x03).
        std::vector<uint8_t> req(static_cast<size_t>(prod->packetSize), 0);
        req[0] = 0x20;
        req[1] = 0x03;
        hid.flushInput();
        hid.write(req.data(), req.size());

        std::vector<uint8_t> resp(static_cast<size_t>(prod->packetSize), 0);
        bool gotList = false;
        for (int attempt = 0; attempt < 6; ++attempt) {
            const int n = hid.read(resp.data(), resp.size(), 150);
            if (n >= 20 && resp[0] == 0x21 && resp[1] == 0x03) {
                gotList = true;
                break;
            }
            if (n <= 0)
                break;
        }

        RgbDeviceInfo info;
        const QString stableKey = entry.serial.isEmpty()
            ? QStringLiteral("1e71:%1").arg(entry.productId, 4, 16, QChar('0'))
            : entry.serial;
        info.id = QStringLiteral("nzxt_hue2:%1").arg(stableKey);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("NZXT");
        info.driver = QStringLiteral("nzxt_hue2");
        info.category = prod->category;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;

        for (int ch = 0; ch < prod->channels; ++ch) {
            int detected = 0;
            if (gotList) {
                const size_t start = 0x0F + static_cast<size_t>(ch * 6);
                for (size_t d = 0; d < 6 && (start + d) < resp.size(); ++d)
                    detected += ledsForAccessoryId(resp[start + d]);
            }
            if (detected == 0 && prod->category == DeviceCategory::Cooler) {
                detected = (ch == 0) ? 8 : (ch == 1 ? 1 : 0);
            }
            info.zones.append({
                QStringLiteral("ch%1").arg(ch + 1),
                QStringLiteral("RGB Channel %1").arg(ch + 1),
                std::min(40, detected > 0 ? detected : 20),
                0,
                40,
                true,
            });
        }

        devices.push_back(std::make_unique<NzxtHue2Device>(std::move(hid), std::move(info), prod->packetSize));
    }
}
