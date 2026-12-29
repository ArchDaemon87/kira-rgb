#include "hardware_scanner.h"

#include "driver_asus_aura.h"
#include "driver_corsair_commander.h"
#include "driver_corsair_dram.h"
#include "driver_ene_smbus.h"
#include "driver_lianli.h"
#include "driver_sysfs_leds.h"
#include "hid_transport.h"
#include "smbus_transport.h"

#include <QDir>
#include <QFile>

namespace {

bool isLegacyOpenRgbRunning() {
    QDir proc("/proc");
    const QStringList pids = proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &pid : pids) {
        bool ok = false;
        pid.toInt(&ok);
        if (!ok)
            continue;
        QFile comm("/proc/" + pid + "/comm");
        if (comm.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString name = QString::fromUtf8(comm.readAll()).trimmed();
            if (name.compare(QStringLiteral("openrgb"), Qt::CaseInsensitive) == 0)
                return true;
        }
    }
    return false;
}

} // namespace

HardwareScanner::ScanResult LinuxHardwareScanner::scan() {
    ScanResult result;

    if (isLegacyOpenRgbRunning()) {
        result.diagnostics.append({
            QStringLiteral("warning"),
            QStringLiteral("Legacy OpenRGB"),
            QStringLiteral("An older OpenRGB process is running in the background and may compete for HID/SMBus controllers."),
            QStringLiteral("Stop the legacy OpenRGB tray app once you switch to OmaRGB."),
        });
    }

    const QVector<HidDeviceEntry> hidEntries = enumerateHidDevices();
    const QVector<I2cAdapterEntry> i2cAdapters = enumerateI2cAdapters();

    scanAsusAuraDevices(hidEntries, result.devices, result.diagnostics);
    scanEneSmbusDevices(i2cAdapters, result.devices, result.diagnostics);
    scanCorsairDramDevices(i2cAdapters, result.devices, result.diagnostics);
    scanLianLiDevices(hidEntries, result.devices, result.diagnostics);
    scanCorsairCommanderDevices(hidEntries, result.devices, result.diagnostics);
    scanSysfsLedDevices(result.devices, result.diagnostics);

    // Inform about non-OpenRGB QMK keyboards if detected (e.g. ZSA Moonlander).
    for (const auto &entry : hidEntries) {
        if (entry.vendorId == 0x3297 && entry.productId == 0x1969 && entry.interfaceNumber == 0) {
            result.diagnostics.append({
                QStringLiteral("info"),
                QStringLiteral("ZSA Moonlander Mark I"),
                QStringLiteral("Detected stock ZSA firmware (lighting managed via Keymapp/Oryx)."),
                QStringLiteral("Flash QMK-OpenRGB/VialRGB firmware only if you want software host control."),
            });
            break;
        }
    }

    return result;
}
