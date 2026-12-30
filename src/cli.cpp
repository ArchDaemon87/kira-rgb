#include "cli.h"

#include "backend.h"
#include "daemon_ipc.h"
#include "effects_engine.h"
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
    out << "Kira-RGB " << QCoreApplication::applicationVersion()
        << " — Modern Omarchy RGB lighting controller\n\n"
        << "Usage:\n"
        << "  kira-rgb [open]                                  Open the graphical window\n"
        << "  kira-rgb daemon                                  Run background lighting daemon & IPC service\n"
        << "  kira-rgb scan [--json]                           Scan and inspect RGB hardware\n"
        << "  kira-rgb status [--json]                         Show current lighting state and devices\n"
        << "  kira-rgb symphony [--brightness N] [--json]      Multi-color Omarchy Theme Symphony across components\n"
        << "  kira-rgb theme [--brightness N] [--json]         Solid Omarchy desktop theme accent across all devices\n"
        << "  kira-rgb off [--json]                            Turn all RGB lighting off\n"
        << "  kira-rgb toggle [--json]                         Toggle Lights Off / On\n"
        << "  kira-rgb restore [--json]                        Re-apply saved lighting state to all devices\n"
        << "  kira-rgb brightness <0-100> [--json]             Set global brightness percentage\n"
        << "  kira-rgb color <hex> [--device <name>] [--brightness N] [--json]\n"
        << "  kira-rgb effect <name> [--theme-colors|--color <hex>] [--color2 <hex>] [--brightness N] [--speed N] [--json]\n"
        << "  kira-rgb device <name> [--effect <name>] [--role accent|secondary|tertiary|palette]\n"
        << "                         [--color <hex>] [--color2 <hex>] [--speed N]\n"
        << "                         [--enable|--disable] [--sync|--custom] [--apply-category] [--json]\n"
        << "  kira-rgb profile [list | save <name> | delete <name> | <name>] [--json]\n"
        << "  kira-rgb --version | --help                      Show version or help\n\n"
        << "Effects:\n"
        << "  off, symphony, theme, static, breathing, gradient, comet, rain,\n"
        << "  starry, aurora, visor, marquee, runway, shift, plasma, rainbow, spectrum\n";
}

void loadStaticOmarchyTheme(Backend &backend) {
    const QString path = QDir::homePath() + QStringLiteral("/.local/state/omarchy/current/theme/colors.toml");
    const Theme::Palette palette = Theme::readThemeColors(path);
    backend.setStaticThemeRoles(deriveThemeRoles(palette.colors));
}

QString resolveDeviceIdFromState(const QJsonObject &state, const QString &query) {
    const QString needle = query.trimmed();
    const QJsonArray devs = state.value(QStringLiteral("devices")).toArray();
    for (const auto &v : devs) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString().compare(needle, Qt::CaseInsensitive) == 0)
            return o.value(QStringLiteral("id")).toString();
    }
    for (const auto &v : devs) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("name")).toString().contains(needle, Qt::CaseInsensitive))
            return o.value(QStringLiteral("id")).toString();
    }
    return {};
}

void printStateHuman(QTextStream &outStream, const QJsonObject &state, bool isScanOrStatus) {
    if (isScanOrStatus) {
        outStream << "Detected " << state.value(QStringLiteral("deviceCount")).toInt() << " RGB devices ("
                  << state.value(QStringLiteral("totalLeds")).toInt() << " LEDs) in "
                  << state.value(QStringLiteral("scanTimeMs")).toInt() << " ms"
                  << " [mode: " << state.value(QStringLiteral("effect")).toString()
                  << ", brightness: " << state.value(QStringLiteral("brightness")).toInt() << "%]:\n";
        for (const auto &v : state.value(QStringLiteral("devices")).toArray()) {
            const QJsonObject m = v.toObject();
            outStream << "  - " << m.value(QStringLiteral("name")).toString()
                      << " [" << m.value(QStringLiteral("transport")).toString() << " "
                      << m.value(QStringLiteral("location")).toString() << "]"
                      << " (" << m.value(QStringLiteral("totalLeds")).toInt() << " LEDs"
                      << ", " << m.value(QStringLiteral("effectiveEffectKey")).toString() << ")\n";
        }
        for (const auto &v : state.value(QStringLiteral("diagnostics")).toArray()) {
            const QJsonObject m = v.toObject();
            outStream << "  [" << m.value(QStringLiteral("severity")).toString() << "] "
                      << m.value(QStringLiteral("source")).toString() << ": "
                      << m.value(QStringLiteral("message")).toString() << "\n";
        }
    } else {
        outStream << "Applied " << state.value(QStringLiteral("effect")).toString() << " across "
                  << state.value(QStringLiteral("deviceCount")).toInt() << " devices ("
                  << state.value(QStringLiteral("totalLeds")).toInt() << " LEDs).\n";
    }
}

} // namespace

bool isDaemonInvocation(int argc, char *argv[]) {
    if (argc < 2)
        return false;
    return QString::fromLocal8Bit(argv[1]).trimmed().toLower() == QStringLiteral("daemon");
}

bool isHeadlessCliInvocation(int argc, char *argv[]) {
    if (argc <= 1)
        return false;
    const QString first = QString::fromLocal8Bit(argv[1]).trimmed();
    // Only bare `kira-rgb`, `kira-rgb open`, or `--gui` launch the graphical window.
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

    bool jsonMode = false;
    bool flagThemeColors = false;
    bool flagEnable = false;
    bool flagDisable = false;
    bool flagSync = false;
    bool flagCustom = false;
    bool flagApplyCategory = false;
    QMap<QString, QString> opts;
    QStringList pos;
    static const QStringList kValueFlags = {
        QStringLiteral("--brightness"), QStringLiteral("--speed"),
        QStringLiteral("--color"),      QStringLiteral("--color2"),
        QStringLiteral("--device"),     QStringLiteral("--effect"),
        QStringLiteral("--role"),
    };

    for (int i = 1; i < args.size(); ++i) {
        const QString a = args[i];
        if (a == "--json") {
            jsonMode = true;
        } else if (a == "--theme-colors") {
            flagThemeColors = true;
        } else if (a == "--enable") {
            flagEnable = true;
        } else if (a == "--disable") {
            flagDisable = true;
        } else if (a == "--sync") {
            flagSync = true;
        } else if (a == "--custom") {
            flagCustom = true;
        } else if (a == "--apply-category") {
            flagApplyCategory = true;
        } else if (a == "-h" || a == "--help" || a == "help") {
            printUsage(outStream);
            return finalize(0);
        } else if (a == "-v" || a == "--version" || a == "version") {
            outStream << "kira-rgb " << QCoreApplication::applicationVersion() << "\n";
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

    // Validate numeric, color, effect, and role options BEFORE mutating any state or config.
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
    if (opts.contains(QStringLiteral("--effect"))) {
        bool okEff = false;
        effectIdFromString(opts.value(QStringLiteral("--effect")), &okEff);
        if (!okEff) {
            errStream << "Error: unknown effect '" << opts.value(QStringLiteral("--effect")) << "'\n";
            return finalize(1);
        }
    }
    if (opts.contains(QStringLiteral("--role"))) {
        bool okRole = false;
        themeRoleFromString(opts.value(QStringLiteral("--role")), &okRole);
        if (!okRole) {
            errStream << "Error: unknown theme role '" << opts.value(QStringLiteral("--role"))
                      << "' (expected accent|secondary|tertiary|palette)\n";
            return finalize(1);
        }
    }

    static const QStringList kValidCmds = {
        QStringLiteral("scan"),       QStringLiteral("status"), QStringLiteral("off"),
        QStringLiteral("toggle"),     QStringLiteral("restore"), QStringLiteral("theme"),
        QStringLiteral("symphony"),   QStringLiteral("brightness"), QStringLiteral("color"),
        QStringLiteral("effect"),     QStringLiteral("device"), QStringLiteral("profile"),
    };
    if (!kValidCmds.contains(cmd)) {
        errStream << "Error: unknown command '" << pos[0] << "'\n";
        printUsage(errStream);
        return finalize(1);
    }

    if (cmd == "brightness") {
        if (pos.size() < 2) {
            errStream << "Error: brightness requires a percentage 0..100\n";
            return finalize(1);
        }
        bool ok = false;
        brightnessVal = pos[1].toInt(&ok);
        if (!ok || brightnessVal < 0 || brightnessVal > 100) {
            errStream << "Error: brightness must be an integer between 0 and 100\n";
            return finalize(1);
        }
        hasBrightness = true;
    } else if (cmd == "color") {
        if (pos.size() < 2) {
            errStream << "Error: color requires a hex value (e.g. kira-rgb color #FF00FF)\n";
            return finalize(1);
        }
        if (!validateHex(pos[1], QStringLiteral("color")))
            return finalize(1);
    } else if (cmd == "effect") {
        if (pos.size() < 2) {
            errStream << "Error: effect requires a name\n";
            return finalize(1);
        }
        bool okEff = false;
        effectIdFromString(pos[1], &okEff);
        if (!okEff) {
            errStream << "Error: unknown effect '" << pos[1] << "'\n";
            return finalize(1);
        }
    } else if (cmd == "device") {
        if (pos.size() < 2) {
            errStream << "Error: device requires a device name or ID\n";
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

    // Fast path: if the real daemon is running (and we are not inside an isolated unit test),
    // dispatch over $XDG_RUNTIME_DIR/kira-rgb.sock for <5 ms zero-contention control.
    const bool allowDaemon = (!scannerOverride && configDirOverride.isEmpty());
    QJsonObject daemonState;
    if (allowDaemon
        && daemonSendRequest(defaultDaemonSocketPath(),
                             QJsonObject{{QStringLiteral("cmd"), QStringLiteral("state")}},
                             &daemonState,
                             nullptr,
                             300)
        && daemonState.value(QStringLiteral("ok")).toBool()) {
        const QString sock = defaultDaemonSocketPath();
        QJsonObject stateObj = daemonState.value(QStringLiteral("state")).toObject();
        auto sendStep = [&](const QJsonObject &req, QJsonObject *respOut = nullptr) -> bool {
            QJsonObject r;
            QString e;
            if (!daemonSendRequest(sock, req, &r, &e, 4000)) {
                errStream << "Error: daemon request failed: " << e << "\n";
                return false;
            }
            if (r.contains(QStringLiteral("state")))
                stateObj = r.value(QStringLiteral("state")).toObject();
            if (respOut)
                *respOut = r;
            if (!r.value(QStringLiteral("ok")).toBool()) {
                const QString errMsg = r.value(QStringLiteral("error")).toString();
                if (!errMsg.isEmpty())
                    errStream << "Error: " << errMsg << "\n";
                return false;
            }
            return true;
        };

        if (cmd == "status") {
            if (jsonMode)
                outStream << QJsonDocument(stateObj).toJson(QJsonDocument::Indented);
            else
                printStateHuman(outStream, stateObj, true);
            return finalize(0);
        }
        if (cmd == "scan") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("scan")}}))
                return finalize(1);
            if (jsonMode)
                outStream << QJsonDocument(stateObj).toJson(QJsonDocument::Indented);
            else
                printStateHuman(outStream, stateObj, true);
            return finalize(0);
        }
        if (cmd == "profile") {
            const QString sub = pos[1].toLower();
            if (sub == "list") {
                if (jsonMode)
                    outStream << QJsonDocument(stateObj.value(QStringLiteral("profiles")).toArray()).toJson(QJsonDocument::Indented);
                else {
                    for (const auto &v : stateObj.value(QStringLiteral("profiles")).toArray()) {
                        const auto m = v.toObject();
                        outStream << "  - " << m.value(QStringLiteral("name")).toString()
                                  << " (" << m.value(QStringLiteral("effectKey")).toString()
                                  << ", " << m.value(QStringLiteral("brightness")).toInt() << "%)\n";
                    }
                }
                return finalize(0);
            }
            if (sub == "save") {
                if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("saveProfile")}, {QStringLiteral("name"), pos[2]}}))
                    return finalize(1);
                if (jsonMode)
                    outStream << QJsonDocument(stateObj).toJson(QJsonDocument::Indented);
                else
                    outStream << "Saved profile '" << pos[2] << "'.\n";
                return finalize(0);
            }
            if (sub == "delete") {
                if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("deleteProfile")}, {QStringLiteral("name"), pos[2]}}))
                    return finalize(1);
                if (jsonMode)
                    outStream << QJsonDocument(stateObj).toJson(QJsonDocument::Indented);
                else
                    outStream << "Deleted profile '" << pos[2] << "'.\n";
                return finalize(0);
            }
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("applyProfile")}, {QStringLiteral("name"), pos[1]}}))
                return finalize(1);
        }

        if (hasBrightness && !sendStep({{QStringLiteral("cmd"), QStringLiteral("setBrightness")}, {QStringLiteral("value"), brightnessVal}}))
            return finalize(1);
        if (hasSpeed && cmd != "device" && !sendStep({{QStringLiteral("cmd"), QStringLiteral("setSpeed")}, {QStringLiteral("value"), speedVal}}))
            return finalize(1);

        if (cmd == "off") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("off")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "toggle") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("toggle")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "theme") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("theme")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "symphony") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("symphony")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "restore" || cmd == "brightness") {
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("restore")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "color") {
            if (opts.contains(QStringLiteral("--device"))) {
                const QString devId = resolveDeviceIdFromState(stateObj, opts.value(QStringLiteral("--device")));
                if (devId.isEmpty()) {
                    errStream << "Error: no detected device matches '" << opts.value(QStringLiteral("--device")) << "'\n";
                    return finalize(1);
                }
                if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceCustomColor")},
                               {QStringLiteral("id"), devId},
                               {QStringLiteral("hex"), pos[1]},
                               {QStringLiteral("syncFlush"), true}}))
                    return finalize(1);
            } else {
                if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("setPrimaryColor")}, {QStringLiteral("hex"), pos[1]}}))
                    return finalize(1);
                if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("setEffect")},
                               {QStringLiteral("effect"), QStringLiteral("static")},
                               {QStringLiteral("syncFlush"), true}}))
                    return finalize(1);
            }
        } else if (cmd == "effect") {
            if (flagThemeColors)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setUseThemeColors")}, {QStringLiteral("value"), true}});
            if (opts.contains(QStringLiteral("--color")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setPrimaryColor")}, {QStringLiteral("hex"), opts.value(QStringLiteral("--color"))}});
            if (opts.contains(QStringLiteral("--color2")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setSecondaryColor")}, {QStringLiteral("hex"), opts.value(QStringLiteral("--color2"))}});
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("setEffect")},
                           {QStringLiteral("effect"), pos[1]},
                           {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        } else if (cmd == "device") {
            const QString devId = resolveDeviceIdFromState(stateObj, pos[1]);
            if (devId.isEmpty()) {
                errStream << "Error: no detected device matches '" << pos[1] << "'\n";
                return finalize(1);
            }
            if (flagEnable)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceEnabled")}, {QStringLiteral("id"), devId}, {QStringLiteral("enabled"), true}});
            if (flagDisable)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceEnabled")}, {QStringLiteral("id"), devId}, {QStringLiteral("enabled"), false}});
            if (flagSync)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceSync")}, {QStringLiteral("id"), devId}, {QStringLiteral("sync"), true}});
            if (flagCustom)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceSync")}, {QStringLiteral("id"), devId}, {QStringLiteral("sync"), false}});
            if (opts.contains(QStringLiteral("--effect")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceEffect")}, {QStringLiteral("id"), devId}, {QStringLiteral("effect"), opts.value(QStringLiteral("--effect"))}});
            if (opts.contains(QStringLiteral("--role")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceThemeRole")}, {QStringLiteral("id"), devId}, {QStringLiteral("role"), opts.value(QStringLiteral("--role"))}});
            if (flagThemeColors)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceColorSource")}, {QStringLiteral("id"), devId}, {QStringLiteral("source"), QStringLiteral("theme")}});
            if (opts.contains(QStringLiteral("--color")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceCustomColor")}, {QStringLiteral("id"), devId}, {QStringLiteral("hex"), opts.value(QStringLiteral("--color"))}});
            if (opts.contains(QStringLiteral("--color2")))
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceCustomSecondaryColor")}, {QStringLiteral("id"), devId}, {QStringLiteral("hex"), opts.value(QStringLiteral("--color2"))}});
            if (hasSpeed)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("setDeviceSpeed")}, {QStringLiteral("id"), devId}, {QStringLiteral("speed"), speedVal}});
            if (flagApplyCategory)
                sendStep({{QStringLiteral("cmd"), QStringLiteral("applyDeviceToCategory")}, {QStringLiteral("id"), devId}});
            if (!sendStep({{QStringLiteral("cmd"), QStringLiteral("restore")}, {QStringLiteral("syncFlush"), true}}))
                return finalize(1);
        }

        if (jsonMode)
            outStream << QJsonDocument(stateObj).toJson(QJsonDocument::Indented);
        else
            printStateHuman(outStream, stateObj, false);
        return finalize(stateObj.value(QStringLiteral("writeOk")).toBool(true) ? 0 : 1);
    }

    // Direct local fallback when daemon is not running (or in unit tests).
    Backend backend(nullptr, std::move(scannerOverride), configDirOverride, false, true, false, false);
    loadStaticOmarchyTheme(backend);
    backend.scanHardwareSync(false);

    if (cmd == "scan" || cmd == "status") {
        const QJsonObject st = backend.stateJson();
        if (jsonMode)
            outStream << QJsonDocument(st).toJson(QJsonDocument::Indented);
        else
            printStateHuman(outStream, st, true);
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
                outStream << QJsonDocument(backend.stateJson()).toJson(QJsonDocument::Indented);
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
                outStream << QJsonDocument(backend.stateJson()).toJson(QJsonDocument::Indented);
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
    if (hasSpeed && cmd != "device")
        backend.setSpeed(speedVal);

    if (cmd == "off") {
        backend.lightsOff();
    } else if (cmd == "toggle") {
        backend.toggleLights();
    } else if (cmd == "theme") {
        backend.enableThemeSync();
    } else if (cmd == "symphony") {
        backend.enableThemeSymphony();
    } else if (cmd == "restore" || cmd == "brightness") {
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
        if (flagThemeColors)
            backend.setUseThemeColors(true);
        if (opts.contains(QStringLiteral("--color")))
            backend.setPrimaryColor(opts.value(QStringLiteral("--color")));
        if (opts.contains(QStringLiteral("--color2")))
            backend.setSecondaryColor(opts.value(QStringLiteral("--color2")));
        backend.setEffect(static_cast<int>(id));
    } else if (cmd == "device") {
        const QString devId = backend.findDeviceId(pos[1]);
        if (devId.isEmpty()) {
            errStream << "Error: no detected device matches '" << pos[1] << "'\n";
            return finalize(1);
        }
        if (flagEnable)
            backend.setDeviceEnabled(devId, true);
        if (flagDisable)
            backend.setDeviceEnabled(devId, false);
        if (flagSync)
            backend.setDeviceSync(devId, true);
        if (flagCustom)
            backend.setDeviceSync(devId, false);
        if (opts.contains(QStringLiteral("--effect")))
            backend.setDeviceEffectByName(devId, opts.value(QStringLiteral("--effect")));
        if (opts.contains(QStringLiteral("--role")))
            backend.setDeviceThemeRole(devId, opts.value(QStringLiteral("--role")));
        if (flagThemeColors)
            backend.setDeviceColorSource(devId, QStringLiteral("theme"));
        if (opts.contains(QStringLiteral("--color")))
            backend.setDeviceCustomColor(devId, opts.value(QStringLiteral("--color")));
        if (opts.contains(QStringLiteral("--color2")))
            backend.setDeviceCustomSecondaryColor(devId, opts.value(QStringLiteral("--color2")));
        if (hasSpeed)
            backend.setDeviceSpeed(devId, speedVal);
        if (flagApplyCategory)
            backend.applyDeviceSettingsToCategory(devId);
    }

    backend.saveConfigNow();
    const bool writeOk = backend.flushHardwareSync();

    if (jsonMode) {
        outStream << QJsonDocument(backend.stateJson()).toJson(QJsonDocument::Indented);
    } else if (writeOk) {
        printStateHuman(outStream, backend.stateJson(), false);
    }

    if (!writeOk) {
        const QVariantMap errs = backend.deviceErrors();
        for (auto it = errs.begin(); it != errs.end(); ++it)
            errStream << "Error: " << it.key() << ": " << it.value().toString() << "\n";
        return finalize(1);
    }
    return finalize(0);
}
