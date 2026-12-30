#include "driver_sysfs_leds.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <unistd.h>

namespace {

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

bool writeText(const QString &path, const QByteArray &text) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(text) == text.size();
}

} // namespace

SysfsMulticolorLedDevice::SysfsMulticolorLedDevice(QString sysfsDir, int maxBrightness,
                                                   QVector<int> channelMap, RgbDeviceInfo info)
    : m_sysfsDir(std::move(sysfsDir))
    , m_maxBrightness(std::max(1, maxBrightness))
    , m_channelMap(std::move(channelMap))
    , m_info(std::move(info)) {}

bool SysfsMulticolorLedDevice::applyColors(const QVector<RgbColor> &colors) {
    const RgbColor c = colors.isEmpty() ? RgbColor{0, 0, 0} : colors.first();
    const uint8_t rgb[3] = {c.r, c.g, c.b};

    // Scale 0..255 channel values to the sysfs LED's max_brightness so kernels never reject with EINVAL.
    QStringList parts;
    for (int idx : m_channelMap) {
        const int raw = (idx >= 0 && idx < 3) ? rgb[idx] : 0;
        const int scaled = (raw * m_maxBrightness + 127) / 255;
        parts.append(QString::number(scaled));
    }

    const bool okIntensity = writeText(m_sysfsDir + "/multi_intensity", (parts.join(' ') + "\n").toUtf8());
    const int brightness = (c.r == 0 && c.g == 0 && c.b == 0) ? 0 : m_maxBrightness;
    const bool okBright = writeText(m_sysfsDir + "/brightness", (QString::number(brightness) + "\n").toUtf8());

    if (okIntensity && okBright)
        m_info.previewColor = c;
    return okIntensity && okBright;
}

void scanSysfsLedDevices(std::vector<std::unique_ptr<RgbDevice>> &devices,
                         QVector<HardwareDiagnostic> &diagnostics) {
    QDir ledsDir("/sys/class/leds");
    const QStringList entries = ledsDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : entries) {
        const QString dirPath = ledsDir.filePath(name);
        if (!QFileInfo::exists(dirPath + "/multi_intensity") || !QFileInfo::exists(dirPath + "/multi_index"))
            continue;

        const QStringList indexTokens = readTrimmed(dirPath + "/multi_index").split(' ', Qt::SkipEmptyParts);
        QVector<int> channelMap;
        for (const QString &tok : indexTokens) {
            if (tok == "red")        channelMap.append(0);
            else if (tok == "green") channelMap.append(1);
            else if (tok == "blue")  channelMap.append(2);
            else                     channelMap.append(-1);
        }
        if (channelMap.isEmpty())
            continue;

        const QByteArray intensityPath = (dirPath + "/multi_intensity").toLocal8Bit();
        const QByteArray brightPath = (dirPath + "/brightness").toLocal8Bit();
        if (::access(intensityPath.constData(), W_OK) != 0 || ::access(brightPath.constData(), W_OK) != 0) {
            diagnostics.append({
                QStringLiteral("info"),
                name,
                QStringLiteral("Linux multicolor LED found at %1 (not writable by user)").arg(dirPath),
                QStringLiteral("Add a udev rule granting write permission if you want Kira-RGB to control it."),
            });
            continue;
        }

        const int maxB = readTrimmed(dirPath + "/max_brightness").toInt();
        RgbDeviceInfo info;
        info.id = QStringLiteral("sysfs:%1").arg(name);
        info.name = name;
        info.vendor = QStringLiteral("Linux");
        info.driver = QStringLiteral("sysfs_leds");
        info.category = DeviceCategory::SystemLed;
        info.transport = QStringLiteral("Sysfs");
        info.location = dirPath;
        info.zones.append({QStringLiteral("led"), QStringLiteral("RGB LED"), 1, 1, 1, false});

        devices.push_back(std::make_unique<SysfsMulticolorLedDevice>(
            dirPath, maxB > 0 ? maxB : 255, channelMap, std::move(info)));
    }
}
