#include "smbus_transport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

uint16_t readHex16(const QString &path) {
    const QString s = readTrimmed(path);
    if (s.isEmpty())
        return 0;
    bool ok = false;
    const uint32_t v = s.toUInt(&ok, 16);
    return ok ? static_cast<uint16_t>(v) : 0;
}

void populatePciIds(const QString &sysBusDir, I2cAdapterEntry &entry) {
    QDir dir(QFileInfo(sysBusDir + "/device").canonicalFilePath());
    for (int depth = 0; depth < 4; ++depth) {
        if (QFileInfo::exists(dir.filePath("vendor")) && QFileInfo::exists(dir.filePath("device"))) {
            entry.pciVendor = readHex16(dir.filePath("vendor"));
            entry.pciDevice = readHex16(dir.filePath("device"));
            entry.pciSubVendor = readHex16(dir.filePath("subsystem_vendor"));
            entry.pciSubDevice = readHex16(dir.filePath("subsystem_device"));
            return;
        }
        if (!dir.cdUp())
            break;
    }
}

} // namespace

QVector<I2cAdapterEntry> enumerateI2cAdapters() {
    QVector<I2cAdapterEntry> out;
    QDir sysI2c("/sys/class/i2c-dev");
    const QStringList entries = sysI2c.entryList({"i2c-*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    for (const QString &node : entries) {
        bool ok = false;
        const int busNum = node.mid(4).toInt(&ok);
        if (!ok)
            continue;

        const QString sysDir = sysI2c.filePath(node);
        I2cAdapterEntry entry;
        entry.busNumber = busNum;
        entry.devPath = "/dev/" + node;
        entry.name = readTrimmed(sysDir + "/name");
        populatePciIds(sysDir, entry);

        const QByteArray cpath = entry.devPath.toLocal8Bit();
        entry.accessible = (::access(cpath.constData(), R_OK | W_OK) == 0);
        out.append(entry);
    }

    return out;
}

SmbusPort::~SmbusPort() {
    close();
}

SmbusPort::SmbusPort(SmbusPort &&other) noexcept
    : m_fd(other.m_fd), m_path(std::move(other.m_path)), m_lastAddr(other.m_lastAddr) {
    other.m_fd = -1;
    other.m_lastAddr = -1;
}

SmbusPort &SmbusPort::operator=(SmbusPort &&other) noexcept {
    if (this != &other) {
        close();
        m_fd = other.m_fd;
        m_path = std::move(other.m_path);
        m_lastAddr = other.m_lastAddr;
        other.m_fd = -1;
        other.m_lastAddr = -1;
    }
    return *this;
}

bool SmbusPort::open(const QString &devPath) {
    close();
    const QByteArray cpath = devPath.toLocal8Bit();
    m_fd = ::open(cpath.constData(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0)
        return false;
    m_path = devPath;
    m_lastAddr = -1;
    return true;
}

void SmbusPort::close() {
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }
    m_path.clear();
    m_lastAddr = -1;
}

bool SmbusPort::setSlaveAddress(uint8_t addr) {
    if (m_fd < 0)
        return false;
    if (m_lastAddr == int(addr))
        return true;
    if (::ioctl(m_fd, I2C_SLAVE, addr) < 0)
        return false;
    m_lastAddr = int(addr);
    return true;
}

int SmbusPort::readByte(uint8_t addr) {
    if (!setSlaveAddress(addr))
        return -1;
    union i2c_smbus_data data {};
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_READ;
    args.command = 0;
    args.size = I2C_SMBUS_BYTE;
    args.data = &data;
    if (::ioctl(m_fd, I2C_SMBUS, &args) < 0)
        return -1;
    return data.byte;
}

int SmbusPort::readByteData(uint8_t addr, uint8_t command) {
    if (!setSlaveAddress(addr))
        return -1;
    union i2c_smbus_data data {};
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_READ;
    args.command = command;
    args.size = I2C_SMBUS_BYTE_DATA;
    args.data = &data;
    if (::ioctl(m_fd, I2C_SMBUS, &args) < 0)
        return -1;
    return data.byte;
}

int SmbusPort::readWordData(uint8_t addr, uint8_t command) {
    if (!setSlaveAddress(addr))
        return -1;
    union i2c_smbus_data data {};
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_READ;
    args.command = command;
    args.size = I2C_SMBUS_WORD_DATA;
    args.data = &data;
    if (::ioctl(m_fd, I2C_SMBUS, &args) < 0)
        return -1;
    return data.word;
}

int SmbusPort::readI2cBlockData(uint8_t addr, uint8_t command, uint8_t *outBuf, uint8_t len) {
    if (!setSlaveAddress(addr) || !outBuf || len == 0 || len > I2C_SMBUS_BLOCK_MAX)
        return -1;
    union i2c_smbus_data data {};
    data.block[0] = len;
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_READ;
    args.command = command;
    args.size = I2C_SMBUS_I2C_BLOCK_DATA;
    args.data = &data;
    if (::ioctl(m_fd, I2C_SMBUS, &args) < 0)
        return -1;
    const uint8_t got = data.block[0] <= len ? data.block[0] : len;
    std::memcpy(outBuf, &data.block[1], got);
    return got;
}

bool SmbusPort::writeByte(uint8_t addr, uint8_t value) {
    if (!setSlaveAddress(addr))
        return false;
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_WRITE;
    args.command = value;
    args.size = I2C_SMBUS_BYTE;
    args.data = nullptr;
    return ::ioctl(m_fd, I2C_SMBUS, &args) >= 0;
}

bool SmbusPort::writeByteData(uint8_t addr, uint8_t command, uint8_t value) {
    if (!setSlaveAddress(addr))
        return false;
    union i2c_smbus_data data {};
    data.byte = value;
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_WRITE;
    args.command = command;
    args.size = I2C_SMBUS_BYTE_DATA;
    args.data = &data;
    return ::ioctl(m_fd, I2C_SMBUS, &args) >= 0;
}

bool SmbusPort::writeWordData(uint8_t addr, uint8_t command, uint16_t value) {
    if (!setSlaveAddress(addr))
        return false;
    union i2c_smbus_data data {};
    data.word = value;
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_WRITE;
    args.command = command;
    args.size = I2C_SMBUS_WORD_DATA;
    args.data = &data;
    return ::ioctl(m_fd, I2C_SMBUS, &args) >= 0;
}

bool SmbusPort::writeBlockData(uint8_t addr, uint8_t command, const uint8_t *payload, uint8_t len) {
    if (!setSlaveAddress(addr) || !payload || len == 0 || len > I2C_SMBUS_BLOCK_MAX)
        return false;
    union i2c_smbus_data data {};
    data.block[0] = len;
    std::memcpy(&data.block[1], payload, len);
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_WRITE;
    args.command = command;
    args.size = I2C_SMBUS_BLOCK_DATA;
    args.data = &data;
    return ::ioctl(m_fd, I2C_SMBUS, &args) >= 0;
}

bool SmbusPort::writeI2cBlockData(uint8_t addr, uint8_t command, const uint8_t *payload, uint8_t len) {
    if (!setSlaveAddress(addr) || !payload || len == 0 || len > I2C_SMBUS_BLOCK_MAX)
        return false;
    union i2c_smbus_data data {};
    data.block[0] = len;
    std::memcpy(&data.block[1], payload, len);
    struct i2c_smbus_ioctl_data args {};
    args.read_write = I2C_SMBUS_WRITE;
    args.command = command;
    args.size = I2C_SMBUS_I2C_BLOCK_DATA;
    args.data = &data;
    return ::ioctl(m_fd, I2C_SMBUS, &args) >= 0;
}

bool SmbusPort::writeRawI2c(uint8_t addr, const uint8_t *payload, size_t len) {
    if (!setSlaveAddress(addr) || !payload || len == 0)
        return false;
    ssize_t n = 0;
    do {
        n = ::write(m_fd, payload, len);
    } while (n < 0 && errno == EINTR);
    return n == static_cast<ssize_t>(len);
}
