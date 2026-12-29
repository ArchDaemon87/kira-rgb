#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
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
    QMap<QString, QVector<RgbColor>> lastFrames;
    QMap<QString, int> applyCounts;
};

class FakeRgbDevice : public RgbDevice {
public:
    FakeRgbDevice(RgbDeviceInfo info, std::shared_ptr<FakeDeviceLog> log)
        : m_info(std::move(info)), m_log(std::move(log)) {}

    RgbDeviceInfo &info() override { return m_info; }
    const RgbDeviceInfo &info() const override { return m_info; }

    bool applyColors(const QVector<RgbColor> &colors) override {
        m_log->lastFrames[m_info.id] = colors;
        m_log->applyCounts[m_info.id] += 1;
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

class OmaRGBTests : public QObject {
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
    }

    void backendScansTurnsOffAndFollowsThemeLive() {
        QTemporaryDir dir, cfgDir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#00AAFF\"\nbackground = \"#101218\"\nforeground = \"#ECEFF4\"\n"));

        Theme theme(dir.path());
        auto log = std::make_shared<FakeDeviceLog>();
        Backend backend(&theme, std::make_unique<FakeScanner>(log), cfgDir.path(), false);
        backend.scanHardwareSync();

        QCOMPARE(backend.deviceCount(), 2);
        QCOMPARE(backend.totalLeds(), 249 + 16);
        QVERIFY(backend.themeSync());
        QCOMPARE(log->lastFrames["lianli:6243168001"].size(), 16);
        QCOMPARE(log->lastFrames["lianli:6243168001"][0], (RgbColor{0x00, 0xAA, 0xFF}));
        QCOMPARE(log->lastFrames["asus_aura:0b05:18f3"][0], (RgbColor{0x00, 0xAA, 0xFF}));

        // Lights Off must black out every LED on every controller including Lian Li.
        backend.lightsOff();
        backend.flushHardwareSync();
        QVERIFY(!backend.lightsOn());
        for (const auto &c : log->lastFrames["lianli:6243168001"])
            QCOMPARE(c, (RgbColor{0, 0, 0}));
        for (const auto &c : log->lastFrames["asus_aura:0b05:18f3"])
            QCOMPARE(c, (RgbColor{0, 0, 0}));

        // Toggle restores ThemeSync and live theme changes push automatically.
        backend.toggleLights();
        backend.flushHardwareSync();
        QVERIFY(backend.themeSync());
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#FF4422\"\nbackground = \"#101218\"\nforeground = \"#ECEFF4\"\n"));
        QTRY_COMPARE(theme.accent(), QColor("#FF4422"));
        QTRY_COMPARE(log->lastFrames["lianli:6243168001"][0], (RgbColor{0xFF, 0x44, 0x22}));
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
            backend.flushHardwareSync();
            QCOMPARE(log->lastFrames["asus_aura:0b05:18f3"].size(), 9 + 60 + 120);
            QCOMPARE(log->lastFrames["lianli:6243168001"][0], (RgbColor{0x00, 0xFF, 0x88}));
        }

        // Reload from config.json and verify zone size, device override, and profile persisted.
        auto log2 = std::make_shared<FakeDeviceLog>();
        Backend reloaded(&theme, std::make_unique<FakeScanner>(log2), cfgDir.path(), false);
        reloaded.scanHardwareSync();
        QCOMPARE(reloaded.totalLeds(), (9 + 60 + 120) + 16);
        QCOMPARE(log2->lastFrames["lianli:6243168001"][0], (RgbColor{0x00, 0xFF, 0x88}));
        QVERIFY(reloaded.applyProfile("Midnight"));
        QVERIFY(reloaded.deleteProfile("Midnight"));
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

        // Down / Up navigates devices.
        QCOMPARE(backend.selectedDeviceIndex(), 0);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(backend.selectedDeviceIndex(), 1);
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(backend.selectedDeviceIndex(), 0);

        // Help overlay opens on ? and closes on Escape.
        auto *help = window->findChild<QObject *>("helpPopup");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Diagnostics dialog opens on D and closes on Escape.
        auto *diag = window->findChild<QObject *>("diagDialog");
        QVERIFY(diag);
        QTest::keyClick(window, Qt::Key_D);
        QTRY_VERIFY(diag->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!diag->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmaRGBTests)
#include "omargb_tests.moc"
