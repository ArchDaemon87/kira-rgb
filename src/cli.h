#pragma once

#include "rgb_driver.h"

#include <QString>
#include <QStringList>
#include <memory>

// Returns true for `kira-rgb daemon` (persistent background lighting & IPC service).
bool isDaemonInvocation(int argc, char *argv[]);

// Returns true for any invocation that should run headlessly (everything except bare `kira-rgb` or `kira-rgb open`).
bool isHeadlessCliInvocation(int argc, char *argv[]);

// Executes the headless CLI command. Accepts optional scanner/configDir overrides for unit testing.
int runCli(const QStringList &args,
           std::unique_ptr<HardwareScanner> scannerOverride = nullptr,
           const QString &configDirOverride = {},
           QString *stdoutCapture = nullptr,
           QString *stderrCapture = nullptr);
