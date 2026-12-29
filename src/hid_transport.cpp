#include "hid_transport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace {

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

int parseInterfaceNumber(const QString &hidrawDir) {
    // Walk up from /sys/class/hidraw/hidrawN/device to find bInterfaceNumber.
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
                // Format: BBBB:VVVVVVVV:PPPPPPPP (hex)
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
        return pr; // 0 = timeout, -1 = error

    ssize_t n = 0;
    do {
        n = ::read(m_fd, buf, maxLen);
    } while (n < 0 && errno == EINTR);
    return static_cast<int>(n);
}

void HidDevice::flushInput() {
    if (m_fd < 0)
        return;
    uint8_t scratch[512];
    while (read(scratch, sizeof(scratch), 0) > 0) {
        // Drain queued reports.
    }
}
