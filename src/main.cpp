// Kira-RGB — Modern Linux-native RGB lighting controller for Omarchy.

#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <csignal>

#include "backend.h"
#include "cli.h"
#include "daemon_ipc.h"
#include "rgb_driver.h"
#include "theme.h"
#include "translator.h"

namespace {

std::atomic<bool> gDaemonStopRequested{false};

void handleSignal(int) {
    gDaemonStopRequested.store(true);
}

// Deterministic, hardware-free device set used only during `omarchy agent look app`
// captures so offscreen screenshots never contend with a running daemon or expose host details.
class DemoRgbDevice final : public RgbDevice {
public:
    explicit DemoRgbDevice(RgbDeviceInfo info) : m_info(std::move(info)) {}
    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }
    bool applyColors(const QVector<RgbColor> &colors) override {
        if (!colors.isEmpty())
            m_info.previewColor = colors.first();
        m_info.writeOk = true;
        m_info.lastError.clear();
        return true;
    }

private:
    RgbDeviceInfo m_info;
};

class ScreenshotDemoScanner final : public HardwareScanner {
public:
    ScanResult scan() override {
        ScanResult res;
        auto add = [&](QString id, QString name, QString vendor, DeviceCategory cat,
                       QString driver, QString transport, QString loc, QString fw,
                       QVector<RgbZone> zones) {
            RgbDeviceInfo info;
            info.id = std::move(id);
            info.name = std::move(name);
            info.vendor = std::move(vendor);
            info.category = cat;
            info.driver = std::move(driver);
            info.transport = std::move(transport);
            info.location = std::move(loc);
            info.firmware = std::move(fw);
            info.zones = std::move(zones);
            res.devices.push_back(std::make_unique<DemoRgbDevice>(std::move(info)));
        };

        add("demo:mb", "Aura Mainboard Controller", "ASUS", DeviceCategory::Motherboard,
            "asus_aura_usb", "USB HID", "/dev/hidraw0", "AULA3-DEMO",
            {{"mainboard", "Mainboard LEDs", 9, 9, 9, false},
             {"argb1", "Addressable RGB Header 1", 120, 0, 500, true},
             {"argb2", "Addressable RGB Header 2", 120, 0, 500, true}});
        add("demo:gpu", "Radeon Graphics Shroud", "ASUS", DeviceCategory::Gpu,
            "ene_smbus", "I2C SMBus", "/dev/i2c-10 @ 0x67", "AUMA0-DEMO",
            {{"gpu", "GPU Shroud", 22, 22, 22, false}});
        add("demo:ram1", "Vengeance RGB Pro #1", "Corsair", DeviceCategory::Memory,
            "corsair_dram", "I2C SMBus", "/dev/i2c-1 @ 0x58", "1.3.66",
            {{"dimm", "DIMM Bar", 10, 10, 10, false}});
        add("demo:ram2", "Vengeance RGB Pro #2", "Corsair", DeviceCategory::Memory,
            "corsair_dram", "I2C SMBus", "/dev/i2c-1 @ 0x59", "1.3.66",
            {{"dimm", "DIMM Bar", 10, 10, 10, false}});
        add("demo:fans", "UNI Hub SL Fan Controller", "Lian Li", DeviceCategory::FanHub,
            "lianli_unihub", "USB HID", "/dev/hidraw1", "v1.8",
            {{"ch1", "Channel 1", 4, 0, 4, true},
             {"ch2", "Channel 2", 4, 0, 4, true},
             {"ch3", "Channel 3", 4, 0, 4, true},
             {"ch4", "Channel 4", 4, 0, 4, true}});
        add("demo:aio", "Commander Core AIO", "Corsair", DeviceCategory::Cooler,
            "corsair_commander_core", "USB HID", "/dev/hidraw2", "2.11.221",
            {{"pump", "AIO Pump", 29, 29, 29, false},
             {"fan1", "Fan Header 1", 8, 0, 34, true},
             {"fan2", "Fan Header 2", 8, 0, 34, true},
             {"fan3", "Fan Header 3", 8, 0, 34, true}});

        res.diagnostics.append({
            QStringLiteral("info"),
            QStringLiteral("Demo Hardware"),
            QStringLiteral("All 6 controllers initialized and verified."),
            QString(),
        });
        return res;
    }
};

} // namespace

int main(int argc, char *argv[]) {
    const bool daemonMode = isDaemonInvocation(argc, argv);
    const bool headless = daemonMode || isHeadlessCliInvocation(argc, argv);
    if (headless && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("kira-rgb");
    app.setApplicationVersion("0.1.0-beta");

    if (daemonMode) {
        // Keep the background daemon alive without any GUI windows even after worker QEventLoopLockers release.
        app.setQuitOnLastWindowClosed(false);
        app.setQuitLockEnabled(false);
        std::signal(SIGINT, handleSignal);
        std::signal(SIGTERM, handleSignal);

        Theme theme;
        Backend backend(&theme, nullptr, {}, false, false, false, false);
        backend.scanHardwareSync(true);

        DaemonServer server(&backend);
        QString startErr;
        if (!server.start(&startErr)) {
            QTextStream(stderr) << "Error: failed to start Kira-RGB daemon: " << startErr << "\n";
            return 1;
        }

        QTimer stopPoll;
        stopPoll.setInterval(200);
        QObject::connect(&stopPoll, &QTimer::timeout, &app, [&] {
            if (gDaemonStopRequested.load())
                app.quit();
        });
        stopPoll.start();

        const int rc = app.exec();
        backend.saveConfigNow();
        return rc;
    }

    if (headless)
        return runCli(app.arguments());

    // Matches the window to kira-rgb.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("kira-rgb");
    app.setWindowIcon(QIcon::fromTheme("kira-rgb", QIcon(":/kira-rgb.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    // During offscreen screenshot captures, isolate config and avoid mutating physical hardware.
    const QString screenshotPath = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT");
    const bool isScreenshotMode = !screenshotPath.isEmpty();
    QTemporaryDir screenshotCfgDir;

    Theme theme;
    Backend backend(&theme,
                    isScreenshotMode ? std::make_unique<ScreenshotDemoScanner>() : nullptr,
                    isScreenshotMode ? screenshotCfgDir.path() : QString(),
                    true,
                    false,
                    isScreenshotMode,
                    !isScreenshotMode);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (isScreenshotMode) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, screenshotPath] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(screenshotPath);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
