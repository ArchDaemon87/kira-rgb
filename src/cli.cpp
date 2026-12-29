#include "cli.h"

#include "backend.h"
#include "theme.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>

namespace {

void printUsage(QTextStream &out) {
    out << "OmaRGB " << QCoreApplication::applicationVersion()
        << " — Modern Omarchy RGB lighting controller\n\n"
        << "Usage:\n"
        << "  omargb [open]                                Open the graphical window\n"
        << "  omargb scan [--json]                         Scan and inspect RGB hardware (read-only)\n"
        << "  omargb status [--json]                       Show current saved lighting state and devices\n"
        << "  omargb off [--json]                          Turn all RGB lighting off\n"
        << "  omargb toggle [--json]                       Toggle Lights Off / On\n"
        << "  omargb restore [--json]                      Re-apply saved lighting state to all devices\n"
        << "  omargb theme [--brightness N] [--json]       Sync all RGB lighting to current Omarchy theme\n"
        << "  omargb color <hex> [--device <name>] [--brightness N] [--json]\n"
        << "  omargb effect <name> [--color <hex>] [--color2 <hex>] [--brightness N] [--speed N] [--json]\n"
        << "  omargb profile [list | save <name> | delete <name> | <name>] [--json]\n"
        << "  omargb --version | --help                    Show version or help\n";
}

QJsonObject buildStateJson(const Backend &backend) {
    QJsonObject obj;
    obj.insert(QStringLiteral("effect"), backend.activeEffectKey());
    obj.insert(QStringLiteral("lightsOn"), backend.lightsOn());
    obj.insert(QStringLiteral("themeSync"), backend.themeSync());
    obj.insert(QStringLiteral("primaryColor"), backend.primaryColor());
    obj.insert(QStringLiteral("secondaryColor"), backend.secondaryColor());
    obj.insert(QStringLiteral("brightness"), backend.brightness());
    obj.insert(QStringLiteral("speed"), backend.speed());
    obj.insert(QStringLiteral("deviceCount"), backend.deviceCount());
    obj.insert(QStringLiteral("totalLeds"), backend.totalLeds());
    obj.insert(QStringLiteral("scanTimeMs"), backend.scanTimeMs());
    obj.insert(QStringLiteral("writeOk"), !backend.hasWriteErrors());
    obj.insert(QStringLiteral("deviceErrors"), QJsonObject::fromVariantMap(backend.deviceErrors()));
    obj.insert(QStringLiteral("devices"), QJsonArray::fromVariantList(backend.devices()));
    obj.insert(QStringLiteral("profiles"), QJsonArray::fromVariantList(backend.profiles()));
    obj.insert(QStringLiteral("diagnostics"), QJsonArray::fromVariantList(backend.diagnostics()));
    return obj;
}

void loadStaticOmarchyTheme(Backend &backend) {
    const QString path = QDir::homePath() + QStringLiteral("/.local/state/omarchy/current/theme/colors.toml");
    const Theme::Palette palette = Theme::readThemeColors(path);
    const QColor accent = palette.colors.value(QStringLiteral("accent"), QColor(QStringLiteral("#FFD60A")));
    QColor secondary = palette.colors.value(QStringLiteral("cyan"));
    if (!secondary.isValid())
        secondary = palette.colors.value(QStringLiteral("blue"), QColor(QStringLiteral("#7AA2F7")));
    backend.setStaticThemeColors(RgbColor::fromQColor(accent), RgbColor::fromQColor(secondary));
}

} // namespace

bool isHeadlessCliInvocation(int argc, char *argv[]) {
    if (argc <= 1)
        return false;
    const QString first = QString::fromLocal8Bit(argv[1]).trimmed();
    // Only bare `omargb`, `omargb open`, or `--gui` launch the graphical window.
    if (first == "open" || first == "--gui")
        return false;
    return true;
}

int runCli(const QStringList &args,
           std::unique_ptr<HardwareScanner> scannerOverride,
           const QString &configDirOverride,
           QString *stdoutCapture,
           QString *stderrCapture) {
    QString outBuf, errBuf;
    QTextStream out(stdoutCapture ? &outBuf : nullptr, QIODevice::WriteOnly);
    QTextStream err(stderrCapture ? &errBuf : nullptr, QIODevice::WriteOnly);
    QTextStream stdOut(stdout);
    QTextStream stdErr(stderr);
    QTextStream &outStream = stdoutCapture ? out : stdOut;
    QTextStream &errStream = stderrCapture ? err : stdErr;

    auto finalize = [&](int code) {
        if (stdoutCapture) *stdoutCapture = outBuf;
        if (stderrCapture) *stderrCapture = errBuf;
        return code;
    };

    if (args.size() < 2)
        return finalize(0);

    // Parse flags anywhere after argv[0] (supports both `--flag val` and `--flag=val`).
    bool jsonMode = false;
    QMap<QString, QString> opts;
    QStringList pos;
    static const QStringList kValueFlags = {
        QStringLiteral("--brightness"), QStringLiteral("--speed"),
        QStringLiteral("--color"), QStringLiteral("--color2"),
        QStringLiteral("--device"),
    };

    for (int i = 1; i < args.size(); ++i) {
        const QString a = args[i];
        if (a == "--json") {
            jsonMode = true;
        } else if (a == "-h" || a == "--help" || a == "help") {
            printUsage(outStream);
            return finalize(0);
        } else if (a == "-v" || a == "--version" || a == "version") {
            outStream << "omargb " << QCoreApplication::applicationVersion() << "\n";
            return finalize(0);
        } else if (a.startsWith("--")) {
            const int eq = a.indexOf('=');
            const QString key = (eq >= 0) ? a.left(eq) : a;
            if (!kValueFlags.contains(key)) {
                errStream << "Error: unknown option '" << a << "'\n";
                return finalize(1);
            }
            if (eq >= 0) {
                opts.insert(key, a.mid(eq + 1));
            } else if (i + 1 < args.size()) {
                opts.insert(key, args[++i]);
            } else {
                errStream << "Error: option '" << key << "' requires a value\n";
                return finalize(1);
            }
        } else {
            pos.append(a);
        }
    }

    if (pos.isEmpty()) {
        errStream << "Error: missing command\n";
        printUsage(errStream);
        return finalize(1);
    }

    const QString cmd = pos[0].toLower();

    // Validate numeric and color options BEFORE mutating any state or config.
    bool hasBrightness = false;
    int brightnessVal = 100;
    if (opts.contains(QStringLiteral("--brightness"))) {
        bool ok = false;
        brightnessVal = opts.value(QStringLiteral("--brightness")).toInt(&ok);
        if (!ok || brightnessVal < 0 || brightnessVal > 100) {
            errStream << "Error: --brightness must be an integer between 0 and 100\n";
            return finalize(1);
        }
        hasBrightness = true;
    }

    bool hasSpeed = false;
    int speedVal = 50;
    if (opts.contains(QStringLiteral("--speed"))) {
        bool ok = false;
        speedVal = opts.value(QStringLiteral("--speed")).toInt(&ok);
        if (!ok || speedVal < 1 || speedVal > 100) {
            errStream << "Error: --speed must be an integer between 1 and 100\n";
            return finalize(1);
        }
        hasSpeed = true;
    }

    auto validateHex = [&](const QString &raw, const QString &label) -> bool {
        bool ok = false;
        RgbColor::fromHex(raw, {}, &ok);
        if (!ok)
            errStream << "Error: invalid hex color for " << label << ": '" << raw << "'\n";
        return ok;
    };

    if (opts.contains(QStringLiteral("--color"))
        && !validateHex(opts.value(QStringLiteral("--color")), QStringLiteral("--color")))
        return finalize(1);
    if (opts.contains(QStringLiteral("--color2"))
        && !validateHex(opts.value(QStringLiteral("--color2")), QStringLiteral("--color2")))
        return finalize(1);

    // Pre-validate command & positional arguments before touching hardware or config.
    static const QStringList kValidCmds = {
        QStringLiteral("scan"), QStringLiteral("status"), QStringLiteral("off"),
        QStringLiteral("toggle"), QStringLiteral("restore"), QStringLiteral("theme"),
        QStringLiteral("color"), QStringLiteral("effect"), QStringLiteral("profile"),
    };
    if (!kValidCmds.contains(cmd)) {
        errStream << "Error: unknown command '" << pos[0] << "'\n";
        printUsage(errStream);
        return finalize(1);
    }

    if (cmd == "color") {
        if (pos.size() < 2) {
            errStream << "Error: color requires a hex value (e.g. omargb color #FF00FF)\n";
            return finalize(1);
        }
        if (!validateHex(pos[1], QStringLiteral("color")))
            return finalize(1);
    } else if (cmd == "effect") {
        if (pos.size() < 2) {
            errStream << "Error: effect requires a name (off|theme|static|breathing|rainbow|spectrum|shift|runway)\n";
            return finalize(1);
        }
        bool okEff = false;
        effectIdFromString(pos[1], &okEff);
        if (!okEff) {
            errStream << "Error: unknown effect '" << pos[1] << "'\n";
            return finalize(1);
        }
    } else if (cmd == "profile") {
        if (pos.size() < 2) {
            errStream << "Error: profile requires a subcommand (list|save <name>|delete <name>|<name>)\n";
            return finalize(1);
        }
        const QString sub = pos[1].toLower();
        if ((sub == "save" || sub == "delete") && pos.size() < 3) {
            errStream << "Error: profile " << sub << " requires a profile name\n";
            return finalize(1);
        }
    }

    // Construct headless Backend (zero worker threads, zero hyprctl spawns).
    Backend backend(nullptr, std::move(scannerOverride), configDirOverride, false, true, false);
    loadStaticOmarchyTheme(backend);
    backend.scanHardwareSync(false);

    if (cmd == "scan" || cmd == "status") {
        if (jsonMode) {
            outStream << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
        } else {
            outStream << "Detected " << backend.deviceCount() << " RGB devices ("
                      << backend.totalLeds() << " LEDs) in " << backend.scanTimeMs() << " ms"
                      << " [mode: " << backend.activeEffectKey()
                      << ", brightness: " << backend.brightness() << "%]:\n";
            for (const auto &v : backend.devices()) {
                const QVariantMap m = v.toMap();
                outStream << "  - " << m["name"].toString()
                          << " [" << m["transport"].toString() << " " << m["location"].toString() << "]"
                          << " (" << m["totalLeds"].toInt() << " LEDs)\n";
            }
            for (const auto &v : backend.diagnostics()) {
                const QVariantMap m = v.toMap();
                outStream << "  [" << m["severity"].toString() << "] " << m["source"].toString()
                          << ": " << m["message"].toString() << "\n";
            }
        }
        return finalize(0);
    }

    if (cmd == "profile") {
        const QString sub = pos[1].toLower();
        if (sub == "list") {
            if (jsonMode) {
                outStream << QJsonDocument(QJsonArray::fromVariantList(backend.profiles())).toJson(QJsonDocument::Indented);
            } else {
                for (const auto &v : backend.profiles()) {
                    const QVariantMap m = v.toMap();
                    outStream << "  - " << m["name"].toString()
                              << " (" << m["effectKey"].toString() << ", " << m["brightness"].toInt() << "%)\n";
                }
            }
            return finalize(0);
        }
        if (sub == "save") {
            if (!backend.saveProfile(pos[2])) {
                errStream << "Error: could not save profile '" << pos[2] << "'\n";
                return finalize(1);
            }
            backend.saveConfigNow();
            if (jsonMode)
                outStream << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
            else
                outStream << "Saved profile '" << pos[2] << "'.\n";
            return finalize(0);
        }
        if (sub == "delete") {
            if (!backend.deleteProfile(pos[2])) {
                errStream << "Error: profile not found: " << pos[2] << "\n";
                return finalize(1);
            }
            backend.saveConfigNow();
            if (jsonMode)
                outStream << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
            else
                outStream << "Deleted profile '" << pos[2] << "'.\n";
            return finalize(0);
        }
        if (!backend.applyProfile(pos[1])) {
            errStream << "Error: profile not found: " << pos[1] << "\n";
            return finalize(1);
        }
    }

    if (hasBrightness)
        backend.setBrightness(brightnessVal);
    if (hasSpeed)
        backend.setSpeed(speedVal);

    if (cmd == "off") {
        backend.lightsOff();
    } else if (cmd == "toggle") {
        backend.toggleLights();
    } else if (cmd == "theme") {
        backend.enableThemeSync();
    } else if (cmd == "restore") {
        // Re-apply currently loaded config state as-is.
    } else if (cmd == "color") {
        if (opts.contains(QStringLiteral("--device"))) {
            const QString query = opts.value(QStringLiteral("--device"));
            const QString devId = backend.findDeviceId(query);
            if (devId.isEmpty()) {
                errStream << "Error: no detected device matches '" << query << "'\n";
                return finalize(1);
            }
            backend.setDeviceCustomColor(devId, pos[1]);
        } else {
            backend.setPrimaryColor(pos[1]);
            backend.setEffect(static_cast<int>(EffectId::Static));
        }
    } else if (cmd == "effect") {
        const EffectId id = effectIdFromString(pos[1]);
        if (opts.contains(QStringLiteral("--color")))
            backend.setPrimaryColor(opts.value(QStringLiteral("--color")));
        if (opts.contains(QStringLiteral("--color2")))
            backend.setSecondaryColor(opts.value(QStringLiteral("--color2")));
        backend.setEffect(static_cast<int>(id));
    }

    backend.saveConfigNow();
    const bool writeOk = backend.flushHardwareSync();

    if (jsonMode) {
        outStream << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
    } else if (writeOk) {
        outStream << "Applied " << backend.activeEffectKey() << " across "
                  << backend.deviceCount() << " devices (" << backend.totalLeds() << " LEDs).\n";
    }

    if (!writeOk) {
        const QVariantMap errs = backend.deviceErrors();
        for (auto it = errs.begin(); it != errs.end(); ++it)
            errStream << "Error: " << it.key() << ": " << it.value().toString() << "\n";
        return finalize(1);
    }
    return finalize(0);
}
