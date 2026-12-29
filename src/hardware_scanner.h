#pragma once

#include "rgb_driver.h"

// Native Linux scanner that enumerates USB HID, I2C/SMBus, and sysfs RGB hardware
// without relying on OpenRGB or any external daemon.
class LinuxHardwareScanner : public HardwareScanner {
public:
    ScanResult scan() override;
};
