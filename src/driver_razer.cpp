#include "driver_razer.h"

#include <QThread>
#include <algorithm>
#include <cstring>

namespace {

constexpr uint16_t kRazerVendorId = 0x1532;

struct RazerProduct {
    uint16_t pid;
    const char *name;
    DeviceCategory category;
    uint8_t txId;
    uint8_t ledId;
    RazerChromaDevice::Protocol protocol;
    int zones;
    int ledsPerZone;
    int maxLedsPerZone;
    bool resizable;
};

constexpr RazerProduct kProducts[] = {
    // Controllers & Cases
    {0x0F1F, "Razer Chroma Addressable RGB Controller", DeviceCategory::FanHub,     0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedArgbHub, 6, 15, 80, true},
    {0x0F13, "Lian Li O11 Dynamic Razer Edition",       DeviceCategory::FanHub,     0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 18, 18, false},
    // Mice
    {0x0078, "Razer Viper",                             DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x007A, "Razer Viper Ultimate (Wired)",            DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x007B, "Razer Viper Ultimate (Wireless)",         DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x008A, "Razer Viper Mini",                        DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x0091, "Razer Viper 8KHz",                        DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x0084, "Razer DeathAdder V2",                     DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  2,  2, false},
    {0x0083, "Razer Basilisk X HyperSpeed",             DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x0085, "Razer Basilisk V2",                       DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  2,  2, false},
    {0x0099, "Razer Basilisk V3",                       DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 11, 11, false},
    {0x005C, "Razer DeathAdder Elite",                  DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  2,  2, false},
    {0x0067, "Razer Naga Trinity",                      DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  3,  3, false},
    // Keyboards
    {0x0228, "Razer BlackWidow Elite",                  DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 22, 22, false},
    {0x024E, "Razer BlackWidow V3",                     DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 22, 22, false},
    {0x025A, "Razer BlackWidow V3 TKL",                 DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 18, 18, false},
    {0x0226, "Razer Huntsman Elite",                    DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 22, 22, false},
    {0x0257, "Razer Huntsman Mini",                     DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 15, 15, false},
    {0x026C, "Razer Huntsman V2",                       DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 22, 22, false},
    {0x026B, "Razer Huntsman V2 TKL",                   DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 18, 18, false},
    {0x0241, "Razer BlackWidow 2019",                   DeviceCategory::Peripheral, 0x1F, 0x05, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 22, 22, false},
    // Mats & Accessories
    {0x0C00, "Razer Firefly",                           DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::StandardMatrix,  1, 15, 15, false},
    {0x0C04, "Razer Firefly V2",                        DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 19, 19, false},
    {0x0C02, "Razer Goliathus Extended Chroma",         DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  1,  1, false},
    {0x0F08, "Razer Base Station Chroma",               DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 15, 15, false},
    {0x0F20, "Razer Base Station V2 Chroma",            DeviceCategory::Peripheral, 0x1F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1,  8,  8, false},
    {0x0517, "Razer Nommo Chroma",                      DeviceCategory::Peripheral, 0x3F, 0x00, RazerChromaDevice::Protocol::ExtendedMatrix,  1, 24, 24, false},
};

const RazerProduct *findRazerProduct(uint16_t pid) {
    for (const auto &p : kProducts) {
        if (p.pid == pid)
            return &p;
    }
    return nullptr;
}

} // namespace

std::array<uint8_t, 91> RazerChromaDevice::buildReport(uint8_t transactionId, uint8_t cmdClass,
                                                       uint8_t cmdId, uint8_t dataSize,
                                                       const uint8_t *args) {
    std::array<uint8_t, 91> pkt {};
    pkt[0] = 0x00; // HID report ID prefix
    // Razer 90-byte report starts at pkt[1]
    pkt[1] = 0x00;          // status = NEW
    pkt[2] = transactionId; // transaction_id
    pkt[3] = 0x00;          // remaining_packets hi
    pkt[4] = 0x00;          // remaining_packets lo
    pkt[5] = 0x00;          // protocol_type
    pkt[6] = dataSize;      // data_size
    pkt[7] = cmdClass;      // command_class
    pkt[8] = cmdId;         // command_id

    if (args && dataSize > 0) {
        const size_t copyLen = std::min<size_t>(dataSize, 80);
        std::memcpy(&pkt[9], args, copyLen);
    }

    // Razer CRC is XOR of report bytes [2..87] (pkt[3..88]).
    uint8_t crc = 0;
    for (size_t i = 3; i <= 88; ++i)
        crc ^= pkt[i];
    pkt[89] = crc;
    pkt[90] = 0x00; // reserved
    return pkt;
}

RazerChromaDevice::RazerChromaDevice(HidDevice hid, RgbDeviceInfo info, uint8_t transactionId,
                                     uint8_t ledId, Protocol protocol)
    : m_hid(std::move(hid))
    , m_info(std::move(info))
    , m_txId(transactionId)
    , m_ledId(ledId)
    , m_protocol(protocol) {}

bool RazerChromaDevice::sendReport(uint8_t cmdClass, uint8_t cmdId, uint8_t dataSize, const uint8_t *args) {
    auto pkt = buildReport(m_txId, cmdClass, cmdId, dataSize, args);
    if (m_hid.sendFeatureReport(pkt.data(), pkt.size()) < 0)
        return false;
    QThread::msleep(2);
    return true;
}

bool RazerChromaDevice::applyColors(const QVector<RgbColor> &colors) {
    if (!m_hid.isOpen())
        return false;

    bool ok = true;
    if (m_protocol == Protocol::ExtendedArgbHub) {
        // Razer Chroma ARGB Controller (6 channels): 0x0F:0x03 per channel, up to 24 LEDs per 90-byte packet.
        if (!m_customModeActive) {
            uint8_t sizes[6] {};
            for (int ch = 0; ch < 6 && ch < m_info.zones.size(); ++ch)
                sizes[ch] = static_cast<uint8_t>(std::min(80, m_info.zones[ch].ledCount));
            sendReport(0x0F, 0x08, 0x06, sizes);

            for (int ch = 0; ch < 6; ++ch) {
                uint8_t modeArgs[6] = {0x00, static_cast<uint8_t>(0x1A + ch), 0x08, 0x00, 0x00, 0x00};
                sendReport(0x0F, 0x02, 0x06, modeArgs);
            }
            m_customModeActive = true;
        }

        int cursor = 0;
        for (int ch = 0; ch < m_info.zones.size() && ch < 6; ++ch) {
            const int count = std::min(80, m_info.zones[ch].ledCount);
            int offset = 0;
            while (offset < count) {
                const int batch = std::min(20, count - offset);
                uint8_t args[80] {};
                args[0] = 0x00;
                args[1] = static_cast<uint8_t>(0x1A + ch); // ARGB channel 1..6
                args[2] = static_cast<uint8_t>(ch);        // row index
                args[3] = static_cast<uint8_t>(offset);    // start col
                args[4] = static_cast<uint8_t>(offset + batch - 1); // stop col
                for (int i = 0; i < batch; ++i) {
                    const RgbColor c = (cursor < colors.size()) ? colors[cursor] : RgbColor{0, 0, 0};
                    ++cursor;
                    args[5 + i * 3 + 0] = c.r;
                    args[5 + i * 3 + 1] = c.g;
                    args[5 + i * 3 + 2] = c.b;
                }
                if (!sendReport(0x0F, 0x03, static_cast<uint8_t>(5 + batch * 3), args))
                    ok = false;
                offset += batch;
            }
        }
    } else if (m_protocol == Protocol::ExtendedMatrix) {
        // Extended matrix static / direct color (0x0F:0x02 effect 0x01 STATIC for 1-LED, or custom frame 0x0F:0x03).
        const int count = m_info.totalLeds();
        if (count <= 1) {
            const RgbColor c = colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first();
            uint8_t args[9] = {0x00, m_ledId, 0x01, 0x00, 0x00, 0x01, c.r, c.g, c.b};
            ok = sendReport(0x0F, 0x02, sizeof(args), args);
        } else {
            if (!m_customModeActive) {
                uint8_t modeArgs[6] = {0x00, m_ledId, 0x08, 0x00, 0x00, 0x00};
                sendReport(0x0F, 0x02, sizeof(modeArgs), modeArgs);
                m_customModeActive = true;
            }
            const int batch = std::min(24, count);
            uint8_t args[80] {};
            args[0] = 0x00;
            args[1] = m_ledId;
            args[2] = 0x00;
            args[3] = 0x00;
            args[4] = static_cast<uint8_t>(batch - 1);
            for (int i = 0; i < batch; ++i) {
                const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
                args[5 + i * 3 + 0] = c.r;
                args[5 + i * 3 + 1] = c.g;
                args[5 + i * 3 + 2] = c.b;
            }
            ok = sendReport(0x0F, 0x03, static_cast<uint8_t>(5 + batch * 3), args);
        }
    } else {
        // Legacy standard matrix (0x03:0x0B custom frame + 0x03:0x0A effect 0x05 custom).
        const int batch = std::min(24, m_info.totalLeds());
        uint8_t args[80] {};
        args[0] = 0xFF;
        args[1] = 0x00;
        args[2] = 0x00;
        args[3] = static_cast<uint8_t>(batch > 0 ? batch - 1 : 0);
        for (int i = 0; i < batch; ++i) {
            const RgbColor c = (i < colors.size()) ? colors[i] : RgbColor{0, 0, 0};
            args[4 + i * 3 + 0] = c.r;
            args[4 + i * 3 + 1] = c.g;
            args[4 + i * 3 + 2] = c.b;
        }
        ok = sendReport(0x03, 0x0B, static_cast<uint8_t>(4 + batch * 3), args);
        uint8_t modeArgs[2] = {0x05, 0x00};
        if (ok && !m_customModeActive) {
            ok = sendReport(0x03, 0x0A, sizeof(modeArgs), modeArgs);
            m_customModeActive = ok;
        }
    }

    if (ok && !colors.isEmpty())
        m_info.previewColor = colors.first();
    return ok;
}

void scanRazerDevices(const QVector<HidDeviceEntry> &hidEntries,
                      std::vector<std::unique_ptr<RgbDevice>> &devices,
                      QVector<HardwareDiagnostic> &diagnostics) {
    QVector<QString> seenKeys;
    for (const auto &entry : hidEntries) {
        if (entry.vendorId != kRazerVendorId)
            continue;
        const auto *prod = findRazerProduct(entry.productId);
        if (!prod)
            continue;
        // Razer control reports live on interface 0 (or interface 2 on some keyboards; pick first matching writable).
        if (entry.interfaceNumber != 0 && entry.interfaceNumber != -1)
            continue;

        const QString key = QStringLiteral("1532:%1:%2")
                                .arg(entry.productId, 4, 16, QChar('0'))
                                .arg(entry.serial);
        if (seenKeys.contains(key))
            continue;
        seenKeys.append(key);

        if (!entry.readable || !entry.writable) {
            diagnostics.append({
                QStringLiteral("error"),
                QString::fromLatin1(prod->name),
                QStringLiteral("Permission denied on %1").arg(entry.devPath),
                QStringLiteral("Install udev uaccess rules for 1532:%1 and reload udev.")
                    .arg(entry.productId, 4, 16, QChar('0')),
            });
            continue;
        }

        HidDevice hid;
        if (!hid.open(entry.devPath))
            continue;

        RgbDeviceInfo info;
        info.id = QStringLiteral("razer:%1").arg(key);
        info.name = QString::fromLatin1(prod->name);
        info.vendor = QStringLiteral("Razer");
        info.driver = QStringLiteral("razer_chroma");
        info.category = prod->category;
        info.transport = QStringLiteral("USB HID");
        info.location = entry.devPath;
        info.serial = entry.serial;

        for (int z = 0; z < prod->zones; ++z) {
            info.zones.append({
                QStringLiteral("zone%1").arg(z + 1),
                prod->zones > 1 ? QStringLiteral("Channel %1").arg(z + 1) : QStringLiteral("Chroma Lighting"),
                prod->ledsPerZone,
                prod->resizable ? 0 : prod->ledsPerZone,
                prod->maxLedsPerZone,
                prod->resizable,
            });
        }

        devices.push_back(std::make_unique<RazerChromaDevice>(
            std::move(hid), std::move(info), prod->txId, prod->ledId, prod->protocol));
    }
}
