#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QMutexLocker>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include "backend.h"
#include "cli.h"
#include "daemon_ipc.h"
#include "driver_asrock_polychrome.h"
#include "driver_corsair_lighting_node.h"
#include "driver_gigabyte_fusion2_usb.h"
#include "driver_lianli.h"
#include "driver_logitech_hidpp.h"
#include "driver_nzxt_hue2.h"
#include "driver_peripherals_extra.h"
#include "driver_razer.h"
#include "effects_engine.h"
#include "rgb_driver.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    if (!from)
        return nullptr;
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

struct FakeDeviceLog {
    mutable QMutex mutex;
    QMap<QString, QVector<RgbColor>> lastFrames;
    QMap<QString, int> applyCounts;
    QMap<QString, QString> failDeviceErrors;
    int applyDelayMs = 0;

    QVector<RgbColor> lastFrame(const QString &id) const {
        QMutexLocker lock(&mutex);
        return lastFrames.value(id);
    }

    int applyCount(const QString &id) const {
        QMutexLocker lock(&mutex);
        return applyCounts.value(id);
    }

    void setFailError(const QString &id, const QString &err) {
        QMutexLocker lock(&mutex);
        if (err.isEmpty())
            failDeviceErrors.remove(id);
        else
            failDeviceErrors[id] = err;
    }
};

class FakeRgbDevice : public RgbDevice {
public:
    FakeRgbDevice(RgbDeviceInfo info, std::shared_ptr<FakeDeviceLog> log)
        : m_info(std::move(info)), m_log(std::move(log)) {}

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override {
        int delayMs = 0;
        QString err;
        {
            QMutexLocker lock(&m_log->mutex);
            delayMs = m_log->applyDelayMs;
            err = m_log->failDeviceErrors.value(m_info.id);
        }
        if (delayMs > 0)
            QThread::msleep(static_cast<unsigned long>(delayMs));

        if (!err.isEmpty()) {
            m_info.writeOk = false;
            m_info.lastError = err;
            return false;
        }

        m_info.writeOk = true;
        m_info.lastError.clear();
        {
            QMutexLocker lock(&m_log->mutex);
            m_log->lastFrames[m_info.id] = colors;
            m_log->applyCounts[m_info.id] += 1;
        }
        if (!colors.isEmpty())
            m_info.previewColor = colors.first();
        return true;
    }

private:
    RgbDeviceInfo m_info;
    std::shared_ptr<FakeDeviceLog> m_log;
};

class FakeScanner : public HardwareScanner {
public:
    explicit FakeScanner(std::shared_ptr<FakeDeviceLog> log, bool includeDiag = true)
        : m_log(std::move(log)), m_includeDiag(includeDiag) {}

    ScanResult scan() override {
        ScanResult res;

        RgbDeviceInfo mobo;
        mobo.id = "asus_aura:0b05:18f3";
        mobo.name = "ASUS ROG STRIX B550-XE";
        mobo.vendor = "ASUS";
        mobo.driver = "asus_aura_usb";
        mobo.category = DeviceCategory::Motherboard;
        mobo.transport = "USB HID";
        mobo.location = "/dev/hidraw7";
        mobo.zones = {
            {"mainboard", "Aura Mainboard", 9, 9, 9, false},
            {"argb1", "Addressable RGB Header 1", 120, 0, 500, true},
            {"argb2", "Addressable RGB Header 2", 120, 0, 500, true},
        };
        res.devices.push_back(std::make_unique<FakeRgbDevice>(mobo, m_log));

        RgbDeviceInfo lianli;
        lianli.id = "lianli:6243168001";
        lianli.name = "Lian Li UNI Hub - SL";
        lianli.vendor = "Lian Li";
        lianli.driver = "lianli_unihub";
        lianli.category = DeviceCategory::FanHub;
        lianli.transport = "USB HID";
        lianli.location = "/dev/hidraw8";
        lianli.zones = {
            {"ch1", "Channel 1", 4, 0, 4, true},
            {"ch2", "Channel 2", 4, 0, 4, true},
            {"ch3", "Channel 3", 4, 0, 4, true},
            {"ch4", "Channel 4", 4, 0, 4, true},
        };
        res.devices.push_back(std::make_unique<FakeRgbDevice>(lianli, m_log));

        if (m_includeDiag) {
            res.diagnostics.append({
                "info",
                "ZSA Moonlander Mark I",
                "Detected stock ZSA firmware.",
                "Managed via Keymapp/Oryx.",
            });
        }
        return res;
    }

private:
    std::shared_ptr<FakeDeviceLog> m_log;
    bool m_includeDiag = true;
};

} // namespace

class KiraRgbTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void effectsRenderAccurately() {
        EffectParams p;
        p.effect = EffectId::Off;
        p.primary = {255, 0, 128};
        p.brightness = 100;
        const auto offFrame = renderEffectFrame(8, 0.0, p);
        QCOMPARE(offFrame.size(), 8);
        for (const auto &c : offFrame)
            QCOMPARE(c, (RgbColor{0, 0, 0}));

        p.effect = EffectId::ThemeSync;
        p.themeAccent = {100, 200, 50};
        p.brightness = 50;
        const auto themeFrame = renderEffectFrame(4, 0.0, p);
        QCOMPARE(themeFrame[0], (RgbColor{50, 100, 25}));

        // Breathing starts at peak brightness so single-frame previews are never pitch black.
        p.effect = EffectId::Breathing;
        p.primary = {200, 100, 50};
        p.brightness = 100;
        const auto breatheStart = renderEffectPhase(4, 0.0, p);
        QCOMPARE(breatheStart[0], (RgbColor{200, 100, 50}));
        const auto breatheMid = renderEffectPhase(4, 1.0, p);
        QVERIFY(breatheMid[0].r < 30);

        p.effect = EffectId::RainbowWave;
        p.brightness = 100;
        const auto wave = renderEffectFrame(6, 0.0, p);
        QCOMPARE(wave.size(), 6);
        QVERIFY(wave[0] != wave[3]);

        p.effect = EffectId::Runway;
        p.primary = {255, 0, 255};
        p.secondary = {255, 255, 0};
        const auto runway = renderEffectFrame(10, 0.25, p);
        QCOMPARE(runway.size(), 10);
        QVERIFY(runway[0] != runway[5]);

        // Verify multi-color ThemeRoles extraction and all extended OpenRGB-style effects.
        QHash<QString, QColor> themeColors{
            {"accent", QColor("#65F5D4")},
            {"splash_accent", QColor("#FF9957")},
            {"cyan", QColor("#65F5D4")},
            {"magenta", QColor("#E695FF")},
            {"blue", QColor("#8EA6FF")},
            {"red", QColor("#FF6D79")},
        };
        const ThemeRoles roles = deriveThemeRoles(themeColors);
        QCOMPARE(roles.accent, (RgbColor{0x65, 0xF5, 0xD4}));
        QCOMPARE(roles.secondary, (RgbColor{0xFF, 0x99, 0x57}));
        QCOMPARE(roles.tertiary, (RgbColor{0xE6, 0x95, 0xFF}));
        QVERIFY(roles.palette.size() >= 4);

        const QVector<EffectId> extended = {
            EffectId::GradientWave, EffectId::Comet, EffectId::Rain, EffectId::StarryNight,
            EffectId::Aurora,       EffectId::Visor, EffectId::Marquee, EffectId::Plasma,
        };
        for (EffectId eid : extended) {
            EffectParams ep;
            ep.effect = eid;
            ep.brightness = 100;
            applyRolePalette(ep, ColorSource::Theme, ThemeRole::Palette, roles, {}, {});
            ep.deviceSeed = 1;
            const auto f1 = renderEffectPhase(12, 0.35, ep);
            QCOMPARE(f1.size(), 12);
            int litSum = 0;
            for (const auto &c : f1)
                litSum += int(c.r) + int(c.g) + int(c.b);
            QVERIFY(litSum > 0);
        }

        // Rain cascades differently per RAM stick via deviceSeed.
        EffectParams rainA;
        rainA.effect = EffectId::Rain;
        applyRolePalette(rainA, ColorSource::Theme, ThemeRole::Palette, roles, {}, {});
        rainA.deviceSeed = 1;
        EffectParams rainB = rainA;
        rainB.deviceSeed = 2;
        QVERIFY(renderEffectPhase(10, 0.42, rainA) != renderEffectPhase(10, 0.42, rainB));
    }

    void hexColorParsingValidatesStrictly() {
        bool ok = false;
        const RgbColor c = RgbColor::fromHex("#0aF41b", {}, &ok);
        QVERIFY(ok);
        QCOMPARE(c, (RgbColor{0x0A, 0xF4, 0x1B}));

        RgbColor::fromHex("#GGGGGG", {}, &ok);
        QVERIFY(!ok);
        RgbColor::fromHex("#12345", {}, &ok);
        QVERIFY(!ok);
        RgbColor::fromHex("", {}, &ok);
        QVERIFY(!ok);
    }

    void backendScansTurnsOffAndFollowsThemeLive() {
        QTemporaryDir dir, cfgDir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml",
                      "accent = \"#00AAFF\"\nsplash_accent = \"#FF9957\"\nmagenta = \"#E695FF\"\n"
                      "background = \"#101218\"\nforeground = \"#ECEFF4\"\n"));

        Theme theme(dir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        QCOMPARE(backend.deviceCount(), 2);
        QCOMPARE(backend.totalLeds(), 249 + 16);
        // Default mode is ThemeSymphony: Lian Li fan hub uses Secondary theme color (#FF9957).
        QVERIFY(backend.themeSymphony());
        QCOMPARE(log->lastFrame("lianli:6243168001").size(), 16);
        QCOMPARE(log->lastFrame("lianli:6243168001")[0], (RgbColor{0xFF, 0x99, 0x57}));

        // Solid Omarchy Theme sync applies accent across all devices.
        backend.enableThemeSync();
        QVERIFY(backend.flushHardwareSync());
        QVERIFY(backend.themeSync());
        QCOMPARE(log->lastFrame("lianli:6243168001")[0], (RgbColor{0x00, 0xAA, 0xFF}));
        QCOMPARE(log->lastFrame("asus_aura:0b05:18f3")[0], (RgbColor{0x00, 0xAA, 0xFF}));

        // Lights Off must black out every LED on every controller including Lian Li.
        backend.lightsOff();
        QVERIFY(backend.flushHardwareSync());
        QVERIFY(!backend.lightsOn());
        for (const auto &c : log->lastFrame("lianli:6243168001"))
            QCOMPARE(c, (RgbColor{0, 0, 0}));
        for (const auto &c : log->lastFrame("asus_aura:0b05:18f3"))
            QCOMPARE(c, (RgbColor{0, 0, 0}));

        // Toggle restores ThemeSync and live theme changes push automatically.
        backend.toggleLights();
        QVERIFY(backend.flushHardwareSync());
        QVERIFY(backend.themeSync());
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#FF4422\"\nbackground = \"#101218\"\nforeground = \"#ECEFF4\"\n"));
        QTRY_COMPARE(theme.accent(), QColor("#FF4422"));
        QTRY_COMPARE(log->lastFrame("lianli:6243168001")[0], (RgbColor{0xFF, 0x44, 0x22}));
    }

    void perDeviceEffectsAndDaemonIpcRoundTrip() {
        QTemporaryDir themeDir, cfgDir, sockDir;
        QVERIFY(QDir(themeDir.path()).mkpath("theme"));
        QVERIFY(write(themeDir.path() + "/theme/colors.toml",
                      "accent = \"#65F5D4\"\nsplash_accent = \"#FF9957\"\nmagenta = \"#E695FF\"\n"));
        Theme theme(themeDir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        // Assign independent per-device Comet + Theme Tertiary role + dynamic add/remove colors, persist, and reload.
        QCOMPARE(backend.activeColors().size(), 2); // Default is 2 colors (Primary & Secondary).
        backend.addColor();
        QCOMPARE(backend.activeColors().size(), 3);
        backend.removeColor(2);
        QCOMPARE(backend.activeColors().size(), 2);

        backend.setDeviceEffectByName("lianli:6243168001", "comet");
        backend.setDeviceThemeRole("lianli:6243168001", "tertiary");
        backend.addDeviceColor("lianli:6243168001", "blue");
        backend.setDeviceSpeed("lianli:6243168001", 72);
        backend.saveConfigNow();

        auto log2 = std::make_shared<FakeDeviceLog>();
        Backend reloaded(&theme, std::make_unique<FakeScanner>(log2), cfgDir.path(), false);
        reloaded.scanHardwareSync();
        bool foundCustom = false;
        for (const auto &v : reloaded.devices()) {
            const auto m = v.toMap();
            if (m.value("id").toString() == "lianli:6243168001") {
                QCOMPARE(m.value("syncWithGlobal").toBool(), false);
                QCOMPARE(m.value("deviceEffectKey").toString(), QString("comet"));
                QCOMPARE(m.value("themeRole").toString(), QString("tertiary"));
                QCOMPARE(m.value("activeColors").toList().size(), 3);
                QCOMPARE(m.value("deviceSpeed").toInt(), 72);
                foundCustom = true;
            }
        }
        QVERIFY(foundCustom);

        // DaemonServer JSON-RPC round-trip over a temp UNIX socket (run client off main thread so server event loop runs).
        const QString sockPath = sockDir.path() + "/kira-rgb-test.sock";
        DaemonServer server(&reloaded, sockPath);
        QString startErr;
        QVERIFY2(server.start(&startErr), qPrintable(startErr));

        auto rpc = [&](const QJsonObject &req, QJsonObject *outResp) -> bool {
            bool ok = false;
            std::atomic<bool> done{false};
            QThread *t = QThread::create([&] {
                ok = daemonSendRequest(sockPath, req, outResp);
                done.store(true);
            });
            t->start();
            while (!done.load())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            t->wait();
            delete t;
            return ok;
        };

        QJsonObject resp;
        QVERIFY(rpc({{"cmd", "ping"}}, &resp));
        QVERIFY(resp.value("pong").toBool());

        QVERIFY(rpc({{"cmd", "setBrightness"}, {"value", 65}, {"syncFlush", true}}, &resp));
        QVERIFY(resp.value("ok").toBool());
        QCOMPARE(resp.value("state").toObject().value("brightness").toInt(), 65);

        QVERIFY(rpc({{"cmd", "off"}, {"syncFlush", true}}, &resp));
        QVERIFY(resp.value("ok").toBool());
        QCOMPARE(log2->lastFrame("lianli:6243168001")[0], (RgbColor{0, 0, 0}));
    }

    void slowDeviceCoalescesFinalLightsOff() {
        QTemporaryDir themeDir, cfgDir;
        Theme theme(themeDir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        // Simulate a slow HID/SMBus controller so the first push is still running when lightsOff() arrives.
        log->applyDelayMs = 40;
        backend.setPrimaryColor("#FF0044");
        QTest::qWait(10);
        backend.lightsOff();

        // The coalesced dirty flag MUST re-push Lights Off once the in-flight frame finishes.
        QTRY_VERIFY_WITH_TIMEOUT(!log->lastFrame("lianli:6243168001").isEmpty()
                                     && log->lastFrame("lianli:6243168001")[0] == (RgbColor{0, 0, 0}),
                                 2000);
        QCOMPARE(log->lastFrame("asus_aura:0b05:18f3")[0], (RgbColor{0, 0, 0}));
    }

    void writeFailureIsTrackedAndSurfaced() {
        QTemporaryDir themeDir, cfgDir;
        Theme theme(themeDir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();
        QVERIFY(!backend.hasWriteErrors());

        log->setFailError("asus_aura:0b05:18f3", "HID write timeout on /dev/hidraw7");
        backend.setPrimaryColor("#00FF00");
        QVERIFY(!backend.flushHardwareSync());
        QVERIFY(backend.hasWriteErrors());
        QCOMPARE(backend.deviceErrors().value("asus_aura:0b05:18f3").toString(),
                 QString("HID write timeout on /dev/hidraw7"));
        // Preview color of the failed device should not claim it updated to #00FF00.
        QVERIFY(backend.previewColors().value("asus_aura:0b05:18f3").toString() != "#00FF00");
        // The healthy controller still succeeded.
        QCOMPARE(backend.previewColors().value("lianli:6243168001").toString(), QString("#00FF00"));

        // Recovery clears the error state.
        log->setFailError("asus_aura:0b05:18f3", {});
        QVERIFY(backend.flushHardwareSync());
        QVERIFY(!backend.hasWriteErrors());
        QVERIFY(backend.deviceErrors().isEmpty());
        QCOMPARE(backend.previewColors().value("asus_aura:0b05:18f3").toString(), QString("#00FF00"));
    }

    void speedChangePreservesAnimationPhaseContinuity() {
        QTemporaryDir themeDir, cfgDir;
        Theme theme(themeDir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        backend.setEffect(static_cast<int>(EffectId::RainbowWave));
        QTest::qWait(80);
        const double before = backend.animationPhase();
        backend.setSpeed(100);
        const double after = backend.animationPhase();
        // Phase should advance smoothly rather than jumping wildly backward or by multiple cycles.
        QVERIFY(after >= before);
        QVERIFY(after - before < 0.25);
    }

    void backendPersistsZonesDevicesAndProfiles() {
        QTemporaryDir themeDir, cfgDir;
        Theme theme(themeDir.path());
        auto log = std::make_shared<FakeDeviceLog>();

        {
            Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
            backend.scanHardwareSync();
            backend.resizeDeviceZone("asus_aura:0b05:18f3", 1, 60);
            backend.setDeviceCustomColor("lianli:6243168001", "#00FF88");
            backend.setPrimaryColor("#AA00FF");
            QVERIFY(backend.saveProfile("Midnight"));
            QVERIFY(backend.flushHardwareSync());
            QCOMPARE(log->lastFrame("asus_aura:0b05:18f3").size(), 9 + 60 + 120);
            QCOMPARE(log->lastFrame("lianli:6243168001")[0], (RgbColor{0x00, 0xFF, 0x88}));
        }

        // Reload from config.json and verify zone size, device override, and profile persisted.
        auto log2 = std::make_shared<FakeDeviceLog>();
        Backend reloaded(&theme, std::make_unique<FakeScanner>(log2), cfgDir.path(), false);
        reloaded.scanHardwareSync();
        QCOMPARE(reloaded.totalLeds(), (9 + 60 + 120) + 16);
        QCOMPARE(log2->lastFrame("lianli:6243168001")[0], (RgbColor{0x00, 0xFF, 0x88}));
        QVERIFY(reloaded.applyProfile("Midnight"));
        QVERIFY(reloaded.deleteProfile("Midnight"));
    }

    void configEdgeCasesCorruptJsonAndEmptyProfiles() {
        QTemporaryDir themeDir, cfgDir;
        Theme theme(themeDir.path());

        // Corrupt JSON surfaces a warning diagnostic instead of silent loss.
        QVERIFY(write(cfgDir.path() + "/config.json", "{ not valid json"));
        {
            auto log = std::make_shared<FakeDeviceLog>();
            Backend backend(&theme, std::make_unique<FakeScanner>(log, false), cfgDir.path(), false);
            backend.scanHardwareSync();
            bool foundConfigWarning = false;
            for (const auto &v : backend.diagnostics()) {
                const auto map = v.toMap();
                if (map.value("severity").toString() == "warning"
                    && map.value("source").toString().contains("Configuration")) {
                    foundConfigWarning = true;
                }
            }
            QVERIFY(foundConfigWarning);
        }

        // Deleting all profiles persists an explicit empty array and does not resurrect defaults.
        QTemporaryDir cfgDir2;
        {
            auto log = std::make_shared<FakeDeviceLog>();
            Backend backend(&theme, std::make_unique<FakeScanner>(log, false), cfgDir2.path(), false);
            const auto initial = backend.profiles();
            QVERIFY(!initial.isEmpty());
            for (const auto &v : initial)
                QVERIFY(backend.deleteProfile(v.toMap().value("name").toString()));
            QVERIFY(backend.profiles().isEmpty());
            backend.saveConfigNow();
        }
        {
            auto log = std::make_shared<FakeDeviceLog>();
            Backend reloaded(&theme, std::make_unique<FakeScanner>(log, false), cfgDir2.path(), false);
            QVERIFY(reloaded.profiles().isEmpty());
        }
    }

    void cliHeadlessCommandsAndValidation() {
        char prog[] = "kira-rgb";
        char openArg[] = "open";
        char scanArg[] = "scan";
        char helpArg[] = "--help";
        char unknownArg[] = "wat";

        char *guiBare[] = {prog};
        char *guiOpen[] = {prog, openArg};
        char *cliScan[] = {prog, scanArg};
        char *cliHelp[] = {prog, helpArg};
        char *cliUnknown[] = {prog, unknownArg};

        QVERIFY(!isHeadlessCliInvocation(1, guiBare));
        QVERIFY(!isHeadlessCliInvocation(2, guiOpen));
        QVERIFY(isHeadlessCliInvocation(2, cliScan));
        QVERIFY(isHeadlessCliInvocation(2, cliHelp));
        QVERIFY(isHeadlessCliInvocation(2, cliUnknown));

        QTemporaryDir cfgDir;
        auto log = std::make_shared<FakeDeviceLog>();
        QString out, err;

        // scan --json
        QCOMPARE(runCli({"kira-rgb", "scan", "--json"}, std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err), 0);
        const auto scanDoc = QJsonDocument::fromJson(out.toUtf8()).object();
        QCOMPARE(scanDoc.value("devices").toArray().size(), 2);
        QCOMPARE(scanDoc.value("totalLeds").toInt(), 265);

        // color with --flag=value syntax
        QCOMPARE(runCli({"kira-rgb", "color", "#00FF88", "--brightness=80", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        const auto colorDoc = QJsonDocument::fromJson(out.toUtf8()).object();
        QCOMPARE(colorDoc.value("primaryColor").toString(), QString("#00FF88"));
        QCOMPARE(colorDoc.value("brightness").toInt(), 80);

        // per-device target (custom color + device subcommand with effect/role)
        QCOMPARE(runCli({"kira-rgb", "color", "#112233", "--device", "Lian Li", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        QCOMPARE(log->lastFrame("lianli:6243168001")[0], (RgbColor{0x0D, 0x1B, 0x28})); // 80% brightness of #112233

        QCOMPARE(runCli({"kira-rgb", "device", "Lian Li", "--effect", "comet", "--role", "secondary", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        QCOMPARE(runCli({"kira-rgb", "symphony", "--brightness", "90", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        QCOMPARE(QJsonDocument::fromJson(out.toUtf8()).object().value("effect").toString(), QString("symphony"));

        // profile save / list / delete
        QCOMPARE(runCli({"kira-rgb", "profile", "save", "Night", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        QCOMPARE(runCli({"kira-rgb", "profile", "list", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);
        QVERIFY(out.contains("Night"));
        QCOMPARE(runCli({"kira-rgb", "profile", "delete", "Night", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 0);

        // Invalid hex must fail BEFORE mutating config.json.
        QFile cfgFile(cfgDir.path() + "/config.json");
        QVERIFY(cfgFile.open(QIODevice::ReadOnly));
        const QByteArray beforeCfg = cfgFile.readAll();
        cfgFile.close();

        QCOMPARE(runCli({"kira-rgb", "color", "#GGGGGG"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 1);
        QVERIFY(!err.isEmpty());
        QVERIFY(cfgFile.open(QIODevice::ReadOnly));
        QCOMPARE(cfgFile.readAll(), beforeCfg);
        cfgFile.close();

        // Out-of-range brightness and unknown command fail cleanly.
        QCOMPARE(runCli({"kira-rgb", "off", "--brightness", "999"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 1);
        QCOMPARE(runCli({"kira-rgb", "unknowncmd"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 1);

        // Hardware write failure exits non-zero.
        log->setFailError("asus_aura:0b05:18f3", "I2C write failed");
        QCOMPARE(runCli({"kira-rgb", "off", "--json"},
                        std::make_unique<FakeScanner>(log), cfgDir.path(), &out, &err),
                 1);
        QVERIFY(!err.isEmpty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir, cfgDir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Space toggles Lights Off and back On.
        QVERIFY(backend.lightsOn());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.lightsOn());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.lightsOn());

        // Highlighted Match Theme button uses theme.accentForeground.
        auto *themeBtn = item(window->contentItem(), "themeSyncButton");
        QVERIFY(themeBtn);
        QCOMPARE(themeBtn->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // primaryHexField stays reactive after editing and reverts invalid input on blur.
        auto *primaryField = item(window->contentItem(), "primaryHexField");
        QVERIFY(primaryField);
        primaryField->forceActiveFocus();
        primaryField->setProperty("text", "#12AB34");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.primaryColor(), QString("#12AB34"));
        // Now change from backend (as a swatch click would) and ensure text updates declaratively.
        backend.setPrimaryColor("#445566");
        QCOMPARE(primaryField->property("text").toString(), QString("#445566"));
        // Invalid input reverts when focus leaves.
        primaryField->forceActiveFocus();
        primaryField->setProperty("text", "#ZZZZZZ");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.primaryColor(), QString("#445566"));
        QCOMPARE(primaryField->property("text").toString(), QString("#445566"));

        // Down selects device 1 (ASUS motherboard); typing digits in its SpinBox must NOT trigger 1..8 shortcuts.
        QCOMPARE(backend.selectedDeviceIndex(), 0);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(backend.selectedDeviceIndex(), 1);
        auto *spinBox = item(window->contentItem(), "zoneSpinBox_1");
        QVERIFY(spinBox);
        auto *spinInput = spinBox->property("contentItem").value<QQuickItem *>();
        QVERIFY(spinInput);
        spinInput->forceActiveFocus();
        QVERIFY(window->property("typing").toBool());
        const int effectBefore = backend.activeEffect();
        QTest::keyClick(window, Qt::Key_1);
        QCOMPARE(backend.activeEffect(), effectBefore);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("typing").toBool());

        // Up navigates back to All Devices.
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(backend.selectedDeviceIndex(), 0);

        // Save profile dialog (S): empty name disables Save button, valid name saves profile.
        auto *profileDlg = window->findChild<QObject *>("profileDialog");
        QVERIFY(profileDlg);
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(profileDlg->property("opened").toBool());
        auto *saveBtn = window->findChild<QObject *>("profileSaveConfirmButton");
        QVERIFY(saveBtn);
        QVERIFY(!saveBtn->property("enabled").toBool());
        auto *nameField = window->findChild<QObject *>("profileNameField");
        QVERIFY(nameField);
        nameField->setProperty("text", "Studio");
        QVERIFY(saveBtn->property("enabled").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!profileDlg->property("visible").toBool());
        bool hasStudio = false;
        for (const auto &p : backend.profiles())
            if (p.toMap().value("name").toString() == "Studio")
                hasStudio = true;
        QVERIFY(hasStudio);

        // Help overlay opens on ? and closes on Escape; D and ? do not stack on each other.
        auto *help = window->findChild<QObject *>("helpPopup");
        auto *diag = window->findChild<QObject *>("diagDialog");
        QVERIFY(help && diag);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_D);
        QVERIFY(!diag->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_D);
        QTRY_VERIFY(diag->property("opened").toBool());
        QTest::keyClick(window, '?');
        QVERIFY(!help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!diag->property("visible").toBool());

        // Live language switch retranslates header status without recreating backend.
        auto *summary = item(window->contentItem(), "summaryLabel");
        QVERIFY(summary);
        QVERIFY(summary->property("text").toString().contains("devices ready"));
        QVERIFY(write(dir.path() + "/language", "da\n"));
        QTRY_VERIFY(summary->property("text").toString().contains("enheder klar"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void vendorProtocolAndScannerCoverage() {
        // Verify Razer 91-byte HID feature report layout and XOR CRC across report bytes [2..87] (pkt[3..88]).
        const uint8_t args[9] = {0x00, 0x05, 0x01, 0x00, 0x00, 0x01, 0x65, 0xF5, 0xD4};
        const auto pkt = RazerChromaDevice::buildReport(0x1F, 0x0F, 0x02, sizeof(args), args);
        QCOMPARE(pkt[0], uint8_t(0x00));
        QCOMPARE(pkt[2], uint8_t(0x1F));
        QCOMPARE(pkt[6], uint8_t(9));
        QCOMPARE(pkt[7], uint8_t(0x0F));
        QCOMPARE(pkt[8], uint8_t(0x02));
        QCOMPARE(pkt[15], uint8_t(0x65));
        QCOMPARE(pkt[16], uint8_t(0xF5));
        QCOMPARE(pkt[17], uint8_t(0xD4));
        uint8_t expectedCrc = 0;
        for (size_t i = 3; i <= 88; ++i)
            expectedCrc ^= pkt[i];
        QCOMPARE(pkt[89], expectedCrc);

        // Verify vendor HID scanners accurately identify devices and report actionable permission diagnostics.
        auto makeDenied = [](uint16_t vid, uint16_t pid, int iface = 0, uint16_t up = 0, uint16_t u = 0) {
            HidDeviceEntry e;
            e.devPath = QStringLiteral("/dev/hidraw99");
            e.vendorId = vid;
            e.productId = pid;
            e.interfaceNumber = iface;
            e.usagePage = up;
            e.usage = u;
            e.readable = false;
            e.writable = false;
            return e;
        };

        const QVector<HidDeviceEntry> synthetic = {
            makeDenied(0x048D, 0x8297),                 // Gigabyte RGB Fusion 2.0 USB
            makeDenied(0x26CE, 0x01A2),                 // ASRock Polychrome USB
            makeDenied(0x1B1C, 0x0C0B),                 // Corsair Lighting Node Pro
            makeDenied(0x1E71, 0x2001),                 // NZXT Hue 2
            makeDenied(0x1532, 0x0F1F),                 // Razer Chroma ARGB Controller
            makeDenied(0x046D, 0xC08B, 1, 0xFF00, 2),   // Logitech G502 HERO
            makeDenied(0x2516, 0x0051, 1),              // AMD Wraith Prism
            makeDenied(0x2516, 0x1011, 0),              // Cooler Master ARGB Controller
            makeDenied(0x1038, 0x1724, 0),              // SteelSeries Rival 600
            makeDenied(0x0CF2, 0xA102, 0, 0xFF72, 0xA1),// Lian Li UNI Hub SL Infinity
        };

        std::vector<std::unique_ptr<RgbDevice>> devices;
        QVector<HardwareDiagnostic> diags;
        scanGigabyteFusion2UsbDevices(synthetic, devices, diags);
        scanAsrockPolychromeDevices(synthetic, devices, diags);
        scanCorsairLightingNodeDevices(synthetic, devices, diags);
        scanNzxtHue2Devices(synthetic, devices, diags);
        scanRazerDevices(synthetic, devices, diags);
        scanLogitechHidppDevices(synthetic, devices, diags);
        scanExtraPeripheralDevices(synthetic, devices, diags);
        scanLianLiDevices(synthetic, devices, diags);

        QVERIFY(devices.empty());
        QCOMPARE(diags.size(), 10);
        for (const auto &d : diags) {
            QCOMPARE(d.severity, QStringLiteral("error"));
            QVERIFY(d.message.contains("Permission denied"));
            QVERIFY(d.hint.contains("udev"));
        }
    }
};

QTEST_MAIN(KiraRgbTests)
#include "kira_rgb_tests.moc"
