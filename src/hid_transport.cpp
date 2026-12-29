#include "hid_transport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

namespace {

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

int parseInterfaceNumber(const QString &hidrawDir) {
    QDir dir(QFileInfo(hidrawDir + "/device").canonicalFilePath());
    for (int depth = 0; depth < 5; ++depth) {
        const QString ifacePath = dir.filePath("bInterfaceNumber");
        if (QFileInfo::exists(ifacePath)) {
            bool ok = false;
            const int val = readTrimmed(ifacePath).toInt(&ok, 16);
            if (ok)
                return val;
        }
        if (!dir.cdUp())
            break;
    }
    return -1;
}

QString readUsbSerial(const QString &hidrawDir) {
    QDir dir(QFileInfo(hidrawDir + "/device").canonicalFilePath());
    for (int depth = 0; depth < 6; ++depth) {
        const QString serialPath = dir.filePath("serial");
        if (QFileInfo::exists(serialPath)) {
            const QString s = readTrimmed(serialPath);
            if (!s.isEmpty())
                return s;
        }
        if (!dir.cdUp())
            break;
    }
    return {};
}

// Parses top-level Usage Page, Usage, and maximum Output Report byte size from a
// Linux sysfs HID report_descriptor without requiring external HID parser libraries.
void parseReportDescriptor(const QString &hidrawDir, HidDeviceEntry &entry) {
    QFile f(hidrawDir + "/device/report_descriptor");
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QByteArray desc = f.readAll();
    const auto *p = reinterpret_cast<const uint8_t *>(desc.constData());
    const int n = desc.size();

    uint32_t reportSizeBits = 0;
    uint32_t reportCount = 0;
    int maxOutBits = 0;
    int i = 0;
    while (i < n) {
        const uint8_t prefix = p[i++];
        if (prefix == 0xFE) { // Long item
            if (i + 1 >= n) break;
            const uint8_t dataLen = p[i];
            i += 2 + dataLen;
            continue;
        }
        const uint8_t sizeCode = prefix & 0x03;
        const int dataLen = (sizeCode == 3) ? 4 : sizeCode;
        if (i + dataLen > n)
            break;
        uint32_t val = 0;
        for (int b = 0; b < dataLen; ++b)
            val |= static_cast<uint32_t>(p[i + b]) << (b * 8);
        i += dataLen;

        const uint8_t tagAndType = prefix & 0xFC;
        if (tagAndType == 0x04 && entry.usagePage == 0) {         // Global: Usage Page
            entry.usagePage = static_cast<uint16_t>(val);
        } else if (tagAndType == 0x08 && entry.usage == 0) {      // Local: Usage
            entry.usage = static_cast<uint16_t>(val);
        } else if (tagAndType == 0x74) {                          // Global: Report Size
            reportSizeBits = val;
        } else if (tagAndType == 0x94) {                          // Global: Report Count
            reportCount = val;
        } else if (tagAndType == 0x90) {                          // Main: Output
            const int bits = static_cast<int>(reportSizeBits * reportCount);
            if (bits > maxOutBits)
                maxOutBits = bits;
        }
    }
    if (maxOutBits > 0)
        entry.outputReportBytes = (maxOutBits + 7) / 8;
}

} // namespace

QVector<HidDeviceEntry> enumerateHidDevices() {
    QVector<HidDeviceEntry> out;
    QDir sysHid("/sys/class/hidraw");
    const QStringList entries = sysHid.entryList({"hidraw*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    for (const QString &node : entries) {
        const QString sysDir = sysHid.filePath(node);
        const QString uevent = readTrimmed(sysDir + "/device/uevent");
        if (uevent.isEmpty())
            continue;

        HidDeviceEntry entry;
        entry.devPath = "/dev/" + node;
        entry.sysfsPath = sysDir;

        const QStringList lines = uevent.split('\n');
        for (const QString &line : lines) {
            if (line.startsWith("HID_ID=")) {
                const QStringList parts = line.mid(7).split(':');
                if (parts.size() == 3) {
                    bool okV = false, okP = false;
                    const uint32_t v = parts[1].toUInt(&okV, 16);
                    const uint32_t p = parts[2].toUInt(&okP, 16);
                    if (okV && okP) {
                        entry.vendorId = static_cast<uint16_t>(v);
                        entry.productId = static_cast<uint16_t>(p);
                    }
                }
            } else if (line.startsWith("HID_NAME=")) {
                entry.name = line.mid(9).trimmed();
            } else if (line.startsWith("HID_UNIQ=")) {
                entry.serial = line.mid(9).trimmed();
            }
        }

        if (entry.vendorId == 0 && entry.productId == 0)
            continue;

        entry.interfaceNumber = parseInterfaceNumber(sysDir);
        if (entry.serial.isEmpty())
            entry.serial = readUsbSerial(sysDir);
        parseReportDescriptor(sysDir, entry);

        const QByteArray cpath = entry.devPath.toLocal8Bit();
        entry.readable = (::access(cpath.constData(), R_OK) == 0);
        entry.writable = (::access(cpath.constData(), W_OK) == 0);
        out.append(entry);
    }

    return out;
}

HidDevice::~HidDevice() {
    close();
}

HidDevice::HidDevice(HidDevice &&other) noexcept
    : m_fd(other.m_fd), m_path(std::move(other.m_path)) {
    other.m_fd = -1;
}

HidDevice &HidDevice::operator=(HidDevice &&other) noexcept {
    if (this != &other) {
        close();
        m_fd = other.m_fd;
        m_path = std::move(other.m_path);
        other.m_fd = -1;
    }
    return *this;
}

bool HidDevice::open(const QString &devPath) {
    close();
    const QByteArray cpath = devPath.toLocal8Bit();
    m_fd = ::open(cpath.constData(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0)
        return false;
    m_path = devPath;
    return true;
}

void HidDevice::close() {
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }
    m_path.clear();
}

int HidDevice::write(const uint8_t *data, size_t len) {
    if (m_fd < 0 || !data || len == 0)
        return -1;
    ssize_t n = 0;
    do {
        n = ::write(m_fd, data, len);
    } while (n < 0 && errno == EINTR);
    return static_cast<int>(n);
}

int HidDevice::sendFeatureReport(const uint8_t *data, size_t len) {
    if (m_fd < 0 || !data || len == 0)
        return -1;
    std::vector<uint8_t> copy(data, data + len);
    int rc = 0;
    do {
        rc = ::ioctl(m_fd, HIDIOCSFEATURE(copy.size()), copy.data());
    } while (rc < 0 && errno == EINTR);
    return rc;
}

int HidDevice::getFeatureReport(uint8_t *buf, size_t len) {
    if (m_fd < 0 || !buf || len == 0)
        return -1;
    int rc = 0;
    do {
        rc = ::ioctl(m_fd, HIDIOCGFEATURE(len), buf);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

int HidDevice::read(uint8_t *buf, size_t maxLen, int timeoutMs) {
    if (m_fd < 0 || !buf || maxLen == 0)
        return -1;

    struct pollfd pfd {};
    pfd.fd = m_fd;
    pfd.events = POLLIN;

    int pr = 0;
    do {
        pr = ::poll(&pfd, 1, timeoutMs);
    } while (pr < 0 && errno == EINTR);

    if (pr <= 0)
        return pr;

    ssize_t n = 0;
    do {
        n = ::read(m_fd, buf, maxLen);
    } while (n < 0 && errno == EINTR);
    return static_cast<int>(n);
}

void HidDevice::flushInput() {
    if (m_fd < 0)
        return;
    // Large enough to drain 1024-byte reports (e.g. Corsair Commander Core v1.x) without truncation.
    uint8_t scratch[2048];
    while (read(scratch, sizeof(scratch), 0) > 0) {
        // Drain queued reports.
    }
}
