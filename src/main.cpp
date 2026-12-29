// omargb — Modern Linux-native RGB lighting controller for Omarchy.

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
#include "theme.h"
#include "translator.h"

namespace {

std::atomic<bool> gDaemonStopRequested{false};

void handleSignal(int) {
    gDaemonStopRequested.store(true);
}

} // namespace

int main(int argc, char *argv[]) {
    const bool daemonMode = isDaemonInvocation(argc, argv);
    const bool headless = daemonMode || isHeadlessCliInvocation(argc, argv);
    if (headless && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("omargb");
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
            QTextStream(stderr) << "Error: failed to start OmaRGB daemon: " << startErr << "\n";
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

    // Matches the window to omargb.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("omargb");
    app.setWindowIcon(QIcon::fromTheme("omargb", QIcon(":/omargb.svg")));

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
                    nullptr,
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
