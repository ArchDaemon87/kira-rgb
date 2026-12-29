#include "cli.h"

#include "backend.h"
#include "theme.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

namespace {

void printUsage(QTextStream &out) {
    out << "OmaRGB " << QCoreApplication::applicationVersion()
        << " — Modern Omarchy RGB lighting controller\n\n"
        << "Usage:\n"
        << "  omargb [open]                            Open the graphical window\n"
        << "  omargb scan [--json]                     Scan and auto-configure RGB hardware\n"
        << "  omargb off [--json]                      Turn all RGB lighting off\n"
        << "  omargb theme [--json]                    Sync all RGB lighting to current Omarchy theme\n"
        << "  omargb color <hex> [--brightness N]      Set all synced devices to a static color\n"
        << "  omargb effect <name> [--color <hex>]     Apply an effect (off|theme|static|breathing|rainbow|spectrum|shift|runway)\n"
        << "  omargb profile <name> [--json]           Apply a saved lighting profile\n"
        << "  omargb --version | --help                Show version or help\n";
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
    obj.insert(QStringLiteral("devices"), QJsonArray::fromVariantList(backend.devices()));
    obj.insert(QStringLiteral("diagnostics"), QJsonArray::fromVariantList(backend.diagnostics()));
    return obj;
}

} // namespace

bool isHeadlessCliInvocation(int argc, char *argv[]) {
    if (argc <= 1)
        return false;
    const QString cmd = QString::fromLocal8Bit(argv[1]).trimmed();
    if (cmd == "open" || cmd.startsWith("--gui"))
        return false;
    static const QStringList kCliCommands = {
        QStringLiteral("-h"), QStringLiteral("--help"), QStringLiteral("help"),
        QStringLiteral("-v"), QStringLiteral("--version"), QStringLiteral("version"),
        QStringLiteral("scan"), QStringLiteral("off"), QStringLiteral("theme"),
        QStringLiteral("color"), QStringLiteral("effect"), QStringLiteral("profile"),
    };
    return kCliCommands.contains(cmd);
}

int runCli(const QStringList &args) {
    QTextStream out(stdout);
    QTextStream err(stderr);

    if (args.size() < 2)
        return 0;

    const QString cmd = args[1];
    const bool jsonMode = args.contains(QStringLiteral("--json"));

    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        printUsage(out);
        return 0;
    }
    if (cmd == "-v" || cmd == "--version" || cmd == "version") {
        out << "omargb " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }

    auto optionValue = [&](const QString &flag) -> QString {
        const int idx = args.indexOf(flag);
        return (idx >= 0 && idx + 1 < args.size()) ? args[idx + 1] : QString();
    };

    Theme theme;
    Backend backend(&theme, nullptr, {}, false);
    backend.scanHardwareSync(false);

    if (cmd == "scan") {
        if (jsonMode) {
            out << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
        } else {
            out << "Detected " << backend.deviceCount() << " RGB devices ("
                << backend.totalLeds() << " LEDs) in " << backend.scanTimeMs() << " ms:\n";
            for (const auto &v : backend.devices()) {
                const QVariantMap m = v.toMap();
                out << "  - " << m["name"].toString()
                    << " [" << m["transport"].toString() << " " << m["location"].toString() << "]"
                    << " (" << m["totalLeds"].toInt() << " LEDs)\n";
            }
            for (const auto &v : backend.diagnostics()) {
                const QVariantMap m = v.toMap();
                out << "  [" << m["severity"].toString() << "] " << m["source"].toString()
                    << ": " << m["message"].toString() << "\n";
            }
        }
        return 0;
    }

    if (const QString brightStr = optionValue(QStringLiteral("--brightness")); !brightStr.isEmpty()) {
        bool ok = false;
        const int b = brightStr.toInt(&ok);
        if (ok)
            backend.setBrightness(b);
    }
    if (const QString speedStr = optionValue(QStringLiteral("--speed")); !speedStr.isEmpty()) {
        bool ok = false;
        const int s = speedStr.toInt(&ok);
        if (ok)
            backend.setSpeed(s);
    }

    if (cmd == "off") {
        backend.lightsOff();
        backend.flushHardwareSync();
    } else if (cmd == "theme") {
        backend.enableThemeSync();
        backend.flushHardwareSync();
    } else if (cmd == "color") {
        if (args.size() < 3 || args[2].startsWith('-')) {
            err << "Error: color requires a hex value (e.g. omargb color #FF00FF)\n";
            return 1;
        }
        backend.setPrimaryColor(args[2]);
        backend.setEffect(static_cast<int>(EffectId::Static));
        backend.flushHardwareSync();
    } else if (cmd == "effect") {
        if (args.size() < 3 || args[2].startsWith('-')) {
            err << "Error: effect requires a name (off|theme|static|breathing|rainbow|spectrum|shift|runway)\n";
            return 1;
        }
        bool ok = false;
        const EffectId id = effectIdFromString(args[2], &ok);
        if (!ok) {
            err << "Error: unknown effect '" << args[2] << "'\n";
            return 1;
        }
        if (const QString c1 = optionValue(QStringLiteral("--color")); !c1.isEmpty())
            backend.setPrimaryColor(c1);
        if (const QString c2 = optionValue(QStringLiteral("--color2")); !c2.isEmpty())
            backend.setSecondaryColor(c2);
        backend.setEffect(static_cast<int>(id));
        backend.flushHardwareSync();
    } else if (cmd == "profile") {
        if (args.size() < 3 || args[2].startsWith('-')) {
            err << "Error: profile requires a profile name\n";
            return 1;
        }
        if (!backend.applyProfile(args[2])) {
            err << "Error: profile not found: " << args[2] << "\n";
            return 1;
        }
        backend.flushHardwareSync();
    } else {
        err << "Error: unknown command '" << cmd << "'\n";
        printUsage(err);
        return 1;
    }

    if (jsonMode) {
        out << QJsonDocument(buildStateJson(backend)).toJson(QJsonDocument::Indented);
    } else {
        out << "Applied " << backend.activeEffectKey() << " across "
            << backend.deviceCount() << " devices (" << backend.totalLeds() << " LEDs).\n";
    }
    return 0;
}
