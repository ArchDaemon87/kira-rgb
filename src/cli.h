#pragma once

#include <QStringList>

// Returns true when argv asks for a headless CLI command (--help, --version, scan, off, theme, color, effect, profile).
bool isHeadlessCliInvocation(int argc, char *argv[]);

// Executes the headless CLI command after QGuiApplication (offscreen) has been constructed.
int runCli(const QStringList &args);
