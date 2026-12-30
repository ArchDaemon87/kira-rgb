import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 740
    minimumWidth: 780
    minimumHeight: 540
    visible: true
    title: "Kira-RGB"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color surfaceColor: theme.colors.lighter_background
                                          ? theme.colors.lighter_background
                                          : (theme.light ? Qt.darker(theme.background, 1.05) : Qt.lighter(theme.background, 1.12))
    readonly property color selectionColor: theme.light
                                            ? Qt.darker(theme.background, 1.12)
                                            : (theme.colors.selection && theme.colors.selection !== theme.background
                                               ? theme.colors.selection
                                               : Qt.lighter(theme.background, 1.24))
    readonly property color borderColor: Qt.alpha(theme.foreground, theme.light ? 0.16 : 0.18)
    readonly property color mutedColor: Qt.alpha(theme.foreground, 0.65)
    readonly property bool typing: profileDialog.opened
                                   || (win.activeFocusItem !== null
                                       && (win.activeFocusItem instanceof TextInput
                                           || win.activeFocusItem instanceof TextEdit))

    property int selectedColorIndex: 0
    property int selectedDeviceColorIndex: 0

    readonly property var selectedDevice: (backend.selectedDeviceIndex > 0
                                           && backend.selectedDeviceIndex <= backend.devices.length)
                                          ? backend.devices[backend.selectedDeviceIndex - 1]
                                          : null

    readonly property int selectedCategoryCount: {
        if (!win.selectedDevice)
            return 0
        let count = 0
        const cat = win.selectedDevice.category
        for (let i = 0; i < backend.devices.length; ++i) {
            if (backend.devices[i].category === cat)
                count++
        }
        return count
    }

    readonly property string selectedDeviceError: (win.selectedDevice && backend.deviceErrors[win.selectedDevice.id])
                                                  ? String(backend.deviceErrors[win.selectedDevice.id])
                                                  : ""

    readonly property var effectCatalog: [
        { id: 8,  key: "1", keyName: "symphony", title: qsTr("Theme Symphony"), subtitle: qsTr("Multi-color theme scene"), animated: true,  dualColor: false },
        { id: 1,  key: "2", keyName: "theme",    title: qsTr("Omarchy Solid"),  subtitle: qsTr("Single desktop accent"),   animated: false, dualColor: false },
        { id: 0,  key: "3", keyName: "off",      title: qsTr("Lights Off"),     subtitle: qsTr("Blackout all LEDs"),       animated: false, dualColor: false },
        { id: 2,  key: "4", keyName: "static",   title: qsTr("Static"),         subtitle: qsTr("Solid color"),             animated: false, dualColor: false },
        { id: 3,  key: "5", keyName: "breathing",title: qsTr("Breathing"),      subtitle: qsTr("Smooth pulsing glow"),     animated: true,  dualColor: false },
        { id: 9,  key: "6", keyName: "gradient", title: qsTr("Gradient Wave"),  subtitle: qsTr("Flowing palette wave"),    animated: true,  dualColor: true  },
        { id: 10, key: "7", keyName: "comet",    title: qsTr("Comet"),          subtitle: qsTr("Shooting glowing trail"),  animated: true,  dualColor: true  },
        { id: 11, key: "8", keyName: "rain",     title: qsTr("Rain"),           subtitle: qsTr("Cascading light drops"),   animated: true,  dualColor: true  },
        { id: 12, key: "9", keyName: "starry",   title: qsTr("Starry Night"),   subtitle: qsTr("Twinkling starfield"),     animated: true,  dualColor: true  },
        { id: 13, key: "",  keyName: "aurora",   title: qsTr("Aurora"),         subtitle: qsTr("Northern lights ribbons"), animated: true,  dualColor: true  },
        { id: 14, key: "",  keyName: "visor",    title: qsTr("Visor"),          subtitle: qsTr("Sweeping scanner beam"),   animated: true,  dualColor: true  },
        { id: 15, key: "",  keyName: "marquee",  title: qsTr("Marquee"),        subtitle: qsTr("Chasing light bands"),     animated: true,  dualColor: true  },
        { id: 7,  key: "",  keyName: "runway",   title: qsTr("Runway"),         subtitle: qsTr("Dual-color wave chase"),   animated: true,  dualColor: true  },
        { id: 6,  key: "",  keyName: "shift",    title: qsTr("Color Shift"),    subtitle: qsTr("Smooth color crossfade"),  animated: true,  dualColor: true  },
        { id: 16, key: "",  keyName: "plasma",   title: qsTr("Plasma"),         subtitle: qsTr("Organic shifting waves"),  animated: true,  dualColor: true  },
        { id: 4,  key: "",  keyName: "rainbow",  title: qsTr("Rainbow Wave"),   subtitle: qsTr("Full spectrum sweep"),     animated: true,  dualColor: false },
        { id: 5,  key: "",  keyName: "spectrum", title: qsTr("Spectrum Cycle"), subtitle: qsTr("Synchronized hue cycle"),  animated: true,  dualColor: false }
    ]

    readonly property var deviceEffectCatalog: [
        { id: 2,  title: qsTr("Static"),         dualColor: false, animated: false },
        { id: 3,  title: qsTr("Breathing"),      dualColor: false, animated: true  },
        { id: 9,  title: qsTr("Gradient Wave"),  dualColor: true,  animated: true  },
        { id: 10, title: qsTr("Comet"),          dualColor: true,  animated: true  },
        { id: 11, title: qsTr("Rain"),           dualColor: true,  animated: true  },
        { id: 12, title: qsTr("Starry Night"),   dualColor: true,  animated: true  },
        { id: 13, title: qsTr("Aurora"),         dualColor: true,  animated: true  },
        { id: 14, title: qsTr("Visor"),          dualColor: true,  animated: true  },
        { id: 15, title: qsTr("Marquee"),        dualColor: true,  animated: true  },
        { id: 7,  title: qsTr("Runway"),         dualColor: true,  animated: true  },
        { id: 6,  title: qsTr("Color Shift"),    dualColor: true,  animated: true  },
        { id: 16, title: qsTr("Plasma"),         dualColor: true,  animated: true  },
        { id: 4,  title: qsTr("Rainbow Wave"),   dualColor: false, animated: true  },
        { id: 5,  title: qsTr("Spectrum Cycle"), dualColor: false, animated: true  }
    ]

    readonly property var activeEffectInfo: {
        for (let i = 0; i < effectCatalog.length; ++i) {
            if (effectCatalog[i].id === backend.activeEffect)
                return effectCatalog[i]
        }
        return effectCatalog[0]
    }

    readonly property string activeSwatchHex: {
        const list = backend.activeColors
        if (!list || list.length === 0)
            return backend.primaryColor
        const idx = Math.max(0, Math.min(list.length - 1, win.selectedColorIndex))
        return list[idx].hex
    }

    readonly property string activeDeviceSwatchHex: {
        if (!win.selectedDevice || !win.selectedDevice.activeColors || win.selectedDevice.activeColors.length === 0)
            return "#FF00FF"
        const list = win.selectedDevice.activeColors
        const idx = Math.max(0, Math.min(list.length - 1, win.selectedDeviceColorIndex))
        return list[idx].hex
    }

    readonly property string maxDiagnosticSeverity: {
        let level = "info"
        for (let i = 0; i < backend.diagnostics.length; ++i) {
            const sev = backend.diagnostics[i].severity
            if (sev === "error") return "error"
            if (sev === "warning") level = "warning"
        }
        return level
    }

    function themeKeyLabel(key) {
        if (key === "accent" || key === "primary") return qsTr("Primary")
        if (key === "secondary") return qsTr("Secondary")
        if (key === "tertiary") return qsTr("Tertiary")
        if (key.length > 0 && key[0] === "#") return key
        return key.length > 0 ? (key.charAt(0).toUpperCase() + key.slice(1)) : qsTr("Primary")
    }

    function effectTitleByKey(keyName) {
        for (let i = 0; i < effectCatalog.length; ++i) {
            if (effectCatalog[i].keyName === keyName)
                return effectCatalog[i].title
        }
        return qsTr("Static")
    }

    function roleLabel(role) {
        if (role === "secondary") return qsTr("Secondary")
        if (role === "tertiary") return qsTr("Tertiary")
        if (role === "palette") return qsTr("Full Palette")
        return qsTr("Primary")
    }

    function categoryLabel(cat) {
        if (cat === "motherboard") return qsTr("Motherboard")
        if (cat === "gpu") return qsTr("Graphics Card")
        if (cat === "memory") return qsTr("Memory")
        if (cat === "fanhub") return qsTr("Fan Hub")
        if (cat === "cooler") return qsTr("Cooler")
        if (cat === "peripheral") return qsTr("Peripheral")
        if (cat === "systemled") return qsTr("System LED")
        return qsTr("Lighting")
    }

    function severityColor(sev) {
        if (sev === "error") return theme.colors.red
        if (sev === "warning") return theme.colors.yellow
        return win.mutedColor
    }

    function formatNumber(n) {
        void translator.language
        return Number(n).toLocaleString(Qt.locale(), "f", 0)
    }

    function selectFirstErrorDevice() {
        for (let i = 0; i < backend.devices.length; ++i) {
            const dev = backend.devices[i]
            if (backend.deviceErrors[dev.id]) {
                backend.selectedDeviceIndex = i + 1
                deviceList.positionViewAtIndex(i, ListView.Contain)
                return
            }
        }
        diagDialog.open()
    }

    // Keyboard-first shortcuts (all disabled while typing in any field, SpinBox, or dialog).
    Shortcut { sequence: "Space"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.toggleLights() }
    Shortcut { sequence: "T"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.enableThemeSymphony() }
    Shortcut { sequence: "R"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.scanHardware() }
    Shortcut { sequence: "S"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: profileDialog.open() }
    Shortcut {
        sequence: "D"
        enabled: !win.typing && !helpPopup.opened
        onActivated: diagDialog.opened ? diagDialog.close() : diagDialog.open()
    }
    Shortcut {
        sequence: "Up"
        enabled: !win.typing && !helpPopup.opened && !diagDialog.opened
        onActivated: {
            backend.selectedDeviceIndex = Math.max(0, backend.selectedDeviceIndex - 1)
            if (backend.selectedDeviceIndex > 0)
                deviceList.positionViewAtIndex(backend.selectedDeviceIndex - 1, ListView.Contain)
        }
    }
    Shortcut {
        sequence: "Down"
        enabled: !win.typing && !helpPopup.opened && !diagDialog.opened
        onActivated: {
            backend.selectedDeviceIndex = Math.min(backend.deviceCount, backend.selectedDeviceIndex + 1)
            if (backend.selectedDeviceIndex > 0)
                deviceList.positionViewAtIndex(backend.selectedDeviceIndex - 1, ListView.Contain)
        }
    }
    Shortcut { sequence: "1"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(8) }
    Shortcut { sequence: "2"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(1) }
    Shortcut { sequence: "3"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(0) }
    Shortcut { sequence: "4"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(2) }
    Shortcut { sequence: "5"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(3) }
    Shortcut { sequence: "6"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(9) }
    Shortcut { sequence: "7"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(10) }
    Shortcut { sequence: "8"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(11) }
    Shortcut { sequence: "9"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(12) }
    Shortcut {
        sequence: "?"
        enabled: !win.typing && !diagDialog.opened
        onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open()
    }
    Shortcut { sequence: "Escape"; enabled: win.typing && !profileDialog.opened; onActivated: rootContent.forceActiveFocus() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        id: rootContent
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top bar: brand, hardware summary, and one-click global lighting actions.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                color: win.surfaceColor

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    spacing: 10

                    Rectangle {
                        Layout.preferredWidth: 12
                        Layout.preferredHeight: 12
                        radius: 6
                        color: backend.lightsOn ? (backend.useThemeColors ? theme.accent : backend.primaryColor) : win.mutedColor
                    }

                    Label {
                        text: "Kira-RGB"
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                    }

                    Rectangle {
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: summaryLabel.implicitWidth + 18
                        radius: Math.min(4, theme.radius)
                        color: theme.background
                        border.color: win.borderColor
                        border.width: 1

                        Label {
                            id: summaryLabel
                            objectName: "summaryLabel"
                            anchors.centerIn: parent
                            font.pixelSize: 12
                            color: win.mutedColor
                            text: backend.scanning
                                  ? qsTr("Scanning...")
                                  : qsTr("%1 · %2 LEDs")
                                        .arg(qsTr("%Ln devices ready", "", backend.deviceCount))
                                        .arg(win.formatNumber(backend.totalLeds))
                        }
                    }

                    Rectangle {
                        visible: backend.daemonConnected
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: daemonLabel.implicitWidth + 16
                        radius: Math.min(4, theme.radius)
                        color: Qt.alpha(theme.colors.green, 0.14)
                        border.color: theme.colors.green
                        border.width: 1

                        Label {
                            id: daemonLabel
                            anchors.centerIn: parent
                            font.pixelSize: 11
                            font.weight: Font.Medium
                            color: theme.colors.green
                            text: qsTr("Background Sync")
                        }
                    }

                    Rectangle {
                        id: writeErrorPill
                        objectName: "writeErrorPill"
                        visible: backend.hasWriteErrors
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: writeErrorLabel.implicitWidth + 18
                        radius: Math.min(4, theme.radius)
                        color: Qt.alpha(theme.colors.red, 0.16)
                        border.color: theme.colors.red
                        border.width: 1

                        Label {
                            id: writeErrorLabel
                            anchors.centerIn: parent
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: theme.colors.red
                            text: qsTr("Write error")
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: win.selectFirstErrorDevice()
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Button {
                        id: themeSyncButton
                        objectName: "themeSyncButton"
                        highlighted: backend.themeSymphony || backend.themeSync
                        Material.roundedScale: theme.radius
                        onClicked: backend.enableThemeSymphony()
                        contentItem: Label {
                            text: qsTr("Match Theme")
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            color: themeSyncButton.highlighted ? theme.accentForeground : theme.foreground
                            font.weight: Font.Medium
                        }
                    }

                    Button {
                        id: powerButton
                        objectName: "powerButton"
                        highlighted: backend.lightsOn && !backend.themeSync && !backend.themeSymphony
                        Material.roundedScale: theme.radius
                        onClicked: backend.toggleLights()
                        contentItem: Label {
                            text: backend.lightsOn ? qsTr("Lights Off") : qsTr("Lights On")
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            color: powerButton.highlighted ? theme.accentForeground : theme.foreground
                            font.weight: Font.Medium
                        }
                    }

                    Button {
                        id: rescanButton
                        objectName: "rescanButton"
                        flat: true
                        Material.roundedScale: theme.radius
                        enabled: !backend.scanning
                        text: qsTr("Rescan")
                        onClicked: backend.scanHardware()
                    }

                    Button {
                        id: helpButton
                        objectName: "helpButton"
                        flat: true
                        Material.roundedScale: theme.radius
                        text: "?"
                        onClicked: {
                            if (diagDialog.opened)
                                diagDialog.close()
                            helpPopup.open()
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.borderColor
                }
            }

            // Main two-pane workspace: detected hardware sidebar + lighting studio.
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left sidebar: All Devices + auto-discovered controllers + diagnostics.
                Rectangle {
                    Layout.preferredWidth: 305
                    Layout.fillHeight: true
                    color: win.surfaceColor

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 6

                        // All Devices pinned row
                        Rectangle {
                            id: allDevicesRow
                            objectName: "allDevicesRow"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 54
                            radius: Math.min(4, theme.radius)
                            color: backend.selectedDeviceIndex === 0 ? win.selectionColor : "transparent"

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 10

                                Rectangle {
                                    Layout.preferredWidth: 10
                                    Layout.preferredHeight: 10
                                    radius: 5
                                    color: backend.lightsOn ? theme.accent : win.mutedColor
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("All Devices")
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: win.activeEffectInfo.title
                                        font.pixelSize: 12
                                        color: win.mutedColor
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    rootContent.forceActiveFocus()
                                    backend.selectedDeviceIndex = 0
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.topMargin: 6
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            text: qsTr("DETECTED HARDWARE")
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            color: win.mutedColor
                        }

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            ListView {
                                id: deviceList
                                objectName: "deviceList"
                                anchors.fill: parent
                                clip: true
                                spacing: 4
                                model: backend.devices

                                delegate: Rectangle {
                                    required property int index
                                    required property var modelData
                                    readonly property string deviceError: backend.deviceErrors[modelData.id]
                                                                          ? String(backend.deviceErrors[modelData.id])
                                                                          : ""
                                    readonly property color livePreviewColor: backend.previewColors[modelData.id]
                                                                              ? backend.previewColors[modelData.id]
                                                                              : modelData.previewColor
                                    width: ListView.view.width
                                    height: 58
                                    radius: Math.min(4, theme.radius)
                                    color: backend.selectedDeviceIndex === (index + 1) ? win.selectionColor : "transparent"

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 12
                                        anchors.rightMargin: 10
                                        spacing: 10

                                        Rectangle {
                                            Layout.preferredWidth: 10
                                            Layout.preferredHeight: 10
                                            radius: 5
                                            color: deviceError !== ""
                                                   ? theme.colors.red
                                                   : (modelData.enabled && backend.lightsOn ? livePreviewColor : win.mutedColor)
                                            border.color: win.borderColor
                                            border.width: 1
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 2

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.name
                                                font.pixelSize: 13
                                                font.weight: Font.Medium
                                                elide: Text.ElideRight
                                                opacity: modelData.enabled ? 1.0 : 0.5
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: qsTr("%1 · %2")
                                                      .arg(win.categoryLabel(modelData.category))
                                                      .arg(win.effectTitleByKey(modelData.effectiveEffectKey))
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }

                                        Label {
                                            visible: deviceError !== "" || !modelData.enabled || !modelData.syncWithGlobal
                                            text: deviceError !== ""
                                                  ? qsTr("Error")
                                                  : (!modelData.enabled ? qsTr("Off") : qsTr("Custom"))
                                            font.pixelSize: 11
                                            font.weight: deviceError !== "" ? Font.DemiBold : Font.Normal
                                            color: deviceError !== ""
                                                   ? theme.colors.red
                                                   : (!modelData.enabled ? win.mutedColor : theme.accent)
                                        }
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: {
                                            rootContent.forceActiveFocus()
                                            backend.selectedDeviceIndex = index + 1
                                        }
                                    }
                                }
                            }

                            Label {
                                anchors.centerIn: parent
                                width: parent.width - 24
                                visible: backend.deviceCount === 0 && !backend.scanning
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                color: win.mutedColor
                                text: qsTr("No RGB controllers detected. Press R to rescan or D for diagnostics.")
                            }
                        }

                        // Diagnostics callout when hardware permissions/conflicts exist.
                        Rectangle {
                            id: diagBanner
                            objectName: "diagBanner"
                            visible: backend.diagnostics.length > 0
                            Layout.fillWidth: true
                            Layout.preferredHeight: 42
                            radius: Math.min(4, theme.radius)
                            color: theme.background
                            border.color: win.maxDiagnosticSeverity === "info"
                                          ? win.borderColor
                                          : win.severityColor(win.maxDiagnosticSeverity)
                            border.width: 1

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                spacing: 8

                                Rectangle {
                                    Layout.preferredWidth: 8
                                    Layout.preferredHeight: 8
                                    radius: 4
                                    color: win.severityColor(win.maxDiagnosticSeverity)
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("%Ln hardware notes", "", backend.diagnostics.length)
                                    font.pixelSize: 12
                                    color: theme.foreground
                                    elide: Text.ElideRight
                                }

                                Label {
                                    text: qsTr("View (D)")
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.accent
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                onClicked: diagDialog.open()
                            }
                        }
                    }

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: win.borderColor
                    }
                }

                // Right detail pane: switches cleanly between All Devices (0) and Single Device (1).
                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: backend.selectedDeviceIndex === 0 ? 0 : 1

                    // Page 0: Global Synchronized Lighting & Effects Studio
                    Item {
                        Flickable {
                            anchors.fill: parent
                            contentWidth: width
                            contentHeight: globalCol.implicitHeight + 36
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            ColumnLayout {
                                id: globalCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 12

                                // Section: Lighting Modes & Effects (17 effects)
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Lighting Mode")
                                            font.pixelSize: 15
                                            font.weight: Font.DemiBold
                                        }
                                        Label {
                                            visible: backend.themeSymphony
                                            text: qsTr("Select any component to customize its effect")
                                            font.pixelSize: 11
                                            color: win.mutedColor
                                        }
                                    }

                                    GridLayout {
                                        Layout.fillWidth: true
                                        columns: width < 580 ? 2 : 4
                                        columnSpacing: 8
                                        rowSpacing: 8

                                        Repeater {
                                            model: win.effectCatalog
                                            delegate: Rectangle {
                                                required property var modelData
                                                readonly property bool active: backend.activeEffect === modelData.id
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 54
                                                radius: theme.radius
                                                color: active ? theme.accent : win.surfaceColor
                                                border.color: active ? theme.accent : win.borderColor
                                                border.width: 1

                                                ColumnLayout {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 10
                                                    anchors.rightMargin: 10
                                                    anchors.topMargin: 7
                                                    anchors.bottomMargin: 7
                                                    spacing: 1

                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: modelData.title
                                                            font.pixelSize: 12
                                                            font.weight: Font.DemiBold
                                                            color: active ? theme.accentForeground : theme.foreground
                                                            elide: Text.ElideRight
                                                        }
                                                        Label {
                                                            visible: modelData.key !== ""
                                                            text: modelData.key
                                                            font.pixelSize: 10
                                                            color: active ? theme.accentForeground : win.mutedColor
                                                            opacity: active ? 0.85 : 0.7
                                                        }
                                                    }

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.subtitle
                                                        font.pixelSize: 10
                                                        color: active ? theme.accentForeground : win.mutedColor
                                                        opacity: active ? 0.9 : 1.0
                                                        elide: Text.ElideRight
                                                    }
                                                }

                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: backend.setEffect(modelData.id)
                                                }
                                            }
                                        }
                                    }
                                }

                                // Section: Colors & Live Omarchy Theme Palette
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: colorCardCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: colorCardCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 12
                                        spacing: 10

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Label {
                                                Layout.fillWidth: true
                                                text: backend.useThemeColors
                                                      ? qsTr("Live Omarchy Theme Palette")
                                                      : qsTr("Custom Colors & Palette")
                                                font.pixelSize: 14
                                                font.weight: Font.DemiBold
                                            }

                                            // Global Color Source toggle: Theme Colors vs Custom Colors
                                            RowLayout {
                                                spacing: 4

                                                Rectangle {
                                                    Layout.preferredHeight: 24
                                                    Layout.preferredWidth: useThemeLbl.implicitWidth + 14
                                                    radius: Math.min(4, theme.radius)
                                                    color: backend.useThemeColors ? theme.accent : theme.background
                                                    border.color: backend.useThemeColors ? theme.accent : win.borderColor
                                                    border.width: 1
                                                    Label {
                                                        id: useThemeLbl
                                                        anchors.centerIn: parent
                                                        text: qsTr("Theme Colors")
                                                        font.pixelSize: 11
                                                        font.weight: Font.Medium
                                                        color: backend.useThemeColors ? theme.accentForeground : theme.foreground
                                                    }
                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: backend.setUseThemeColors(true)
                                                    }
                                                }

                                                Rectangle {
                                                    Layout.preferredHeight: 24
                                                    Layout.preferredWidth: useCustomLbl.implicitWidth + 14
                                                    radius: Math.min(4, theme.radius)
                                                    color: !backend.useThemeColors ? theme.accent : theme.background
                                                    border.color: !backend.useThemeColors ? theme.accent : win.borderColor
                                                    border.width: 1
                                                    Label {
                                                        id: useCustomLbl
                                                        anchors.centerIn: parent
                                                        text: qsTr("Custom")
                                                        font.pixelSize: 11
                                                        font.weight: Font.Medium
                                                        color: !backend.useThemeColors ? theme.accentForeground : theme.foreground
                                                    }
                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: backend.setUseThemeColors(false)
                                                    }
                                                }
                                            }
                                        }

                                        // Dynamic Active Color Stops (default 2: Primary & Secondary; user can add or remove)
                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: backend.activeColors
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    readonly property bool selected: Math.min(win.selectedColorIndex, backend.activeColors.length - 1) === modelData.index
                                                    width: stopRow.implicitWidth + 14
                                                    height: 32
                                                    radius: Math.min(4, theme.radius)
                                                    color: selected ? win.selectionColor : theme.background
                                                    border.color: selected ? theme.accent : win.borderColor
                                                    border.width: selected ? 2 : 1

                                                    RowLayout {
                                                        id: stopRow
                                                        anchors.centerIn: parent
                                                        spacing: 6

                                                        Item {
                                                            Layout.preferredWidth: stopInner.implicitWidth + 2
                                                            Layout.preferredHeight: 26

                                                            RowLayout {
                                                                id: stopInner
                                                                anchors.centerIn: parent
                                                                spacing: 6

                                                                Rectangle {
                                                                    Layout.preferredWidth: 12
                                                                    Layout.preferredHeight: 12
                                                                    radius: 6
                                                                    color: modelData.hex
                                                                    border.color: win.borderColor
                                                                    border.width: 1
                                                                }

                                                                Label {
                                                                    text: backend.useThemeColors ? win.themeKeyLabel(modelData.key) : modelData.hex
                                                                    font.pixelSize: 12
                                                                    font.weight: selected ? Font.DemiBold : Font.Normal
                                                                }
                                                            }

                                                            MouseArea {
                                                                anchors.fill: parent
                                                                onClicked: win.selectedColorIndex = modelData.index
                                                            }
                                                        }

                                                        Rectangle {
                                                            visible: backend.activeColors.length > 1
                                                            objectName: "removeGlobalColor_" + modelData.index
                                                            Layout.preferredWidth: 18
                                                            Layout.preferredHeight: 18
                                                            radius: Math.min(4, theme.radius)
                                                            color: rmColArea.containsMouse ? Qt.alpha(theme.colors.red, 0.18) : "transparent"

                                                            Label {
                                                                anchors.centerIn: parent
                                                                text: "×"
                                                                font.pixelSize: 13
                                                                color: rmColArea.containsMouse ? theme.colors.red : win.mutedColor
                                                            }

                                                            MouseArea {
                                                                id: rmColArea
                                                                anchors.fill: parent
                                                                hoverEnabled: true
                                                                onClicked: {
                                                                    backend.removeColor(modelData.index)
                                                                    if (win.selectedColorIndex >= backend.activeColors.length)
                                                                        win.selectedColorIndex = Math.max(0, backend.activeColors.length - 1)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }

                                            Rectangle {
                                                objectName: "addGlobalColorButton"
                                                visible: backend.activeColors.length < 8
                                                width: addColLbl.implicitWidth + 18
                                                height: 32
                                                radius: Math.min(4, theme.radius)
                                                color: "transparent"
                                                border.color: win.borderColor
                                                border.width: 1

                                                Label {
                                                    id: addColLbl
                                                    anchors.centerIn: parent
                                                    text: qsTr("+ Add Color")
                                                    font.pixelSize: 12
                                                    font.weight: Font.Medium
                                                    color: theme.accent
                                                }

                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: {
                                                        backend.addColor("")
                                                        win.selectedColorIndex = Math.max(0, backend.activeColors.length - 1)
                                                    }
                                                }
                                            }
                                        }

                                        // Swatches to pick color for the selected stop (live theme roles or custom palette)
                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: backend.useThemeColors ? backend.availableThemeColors : backend.themePaletteSwatches
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    readonly property bool selected: win.activeSwatchHex === modelData.hex
                                                    width: 32
                                                    height: 32
                                                    radius: Math.min(4, theme.radius)
                                                    color: modelData.hex
                                                    border.color: selected ? theme.foreground : win.borderColor
                                                    border.width: selected ? 2 : 1

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: {
                                                            const idx = Math.max(0, Math.min(backend.activeColors.length - 1, win.selectedColorIndex))
                                                            if (backend.useThemeColors)
                                                                backend.setColorAt(idx, modelData.key)
                                                            else if (idx === 0)
                                                                backend.setPrimaryColor(modelData.hex)
                                                            else
                                                                backend.setColorAt(idx, modelData.hex)
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 12

                                            Rectangle {
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                radius: Math.min(4, theme.radius)
                                                color: win.activeSwatchHex
                                                border.color: win.borderColor
                                                border.width: 1
                                            }
                                            TextField {
                                                id: primaryHexField
                                                objectName: "primaryHexField"
                                                Layout.preferredWidth: 150
                                                placeholderText: qsTr("Primary Hex")
                                                Material.roundedScale: theme.radius
                                                onEditingFinished: {
                                                    const idx = Math.max(0, Math.min(backend.activeColors.length - 1, win.selectedColorIndex))
                                                    if (idx === 0)
                                                        backend.setPrimaryColor(text)
                                                    else {
                                                        backend.setUseThemeColors(false)
                                                        backend.setColorAt(idx, text)
                                                    }
                                                }
                                                onAccepted: focus = false
                                            }
                                            Binding {
                                                target: primaryHexField
                                                property: "text"
                                                value: win.activeSwatchHex
                                                when: !primaryHexField.activeFocus
                                            }

                                            Item { Layout.fillWidth: true }
                                        }
                                    }
                                }

                                // Section: Brightness & Speed
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: slidersCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: slidersCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 12
                                        spacing: 6

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label {
                                                Layout.preferredWidth: 110
                                                text: qsTr("Brightness")
                                                font.weight: Font.Medium
                                            }
                                            Slider {
                                                id: brightnessSlider
                                                objectName: "brightnessSlider"
                                                Layout.fillWidth: true
                                                from: 0
                                                to: 100
                                                stepSize: 1
                                                value: backend.brightness
                                                onMoved: backend.setBrightness(Math.round(value))
                                            }
                                            Label {
                                                Layout.preferredWidth: 48
                                                horizontalAlignment: Text.AlignRight
                                                text: qsTr("%1%").arg(win.formatNumber(backend.brightness))
                                                color: win.mutedColor
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            opacity: win.activeEffectInfo.animated ? 1.0 : 0.45
                                            Label {
                                                Layout.preferredWidth: 110
                                                text: qsTr("Speed")
                                                font.weight: Font.Medium
                                            }
                                            Slider {
                                                id: speedSlider
                                                objectName: "speedSlider"
                                                Layout.fillWidth: true
                                                enabled: win.activeEffectInfo.animated
                                                from: 1
                                                to: 100
                                                stepSize: 1
                                                value: backend.speed
                                                onMoved: backend.setSpeed(Math.round(value))
                                            }
                                            Label {
                                                Layout.preferredWidth: 48
                                                horizontalAlignment: Text.AlignRight
                                                text: qsTr("%1%").arg(win.formatNumber(backend.speed))
                                                color: win.mutedColor
                                            }
                                        }
                                    }
                                }

                                // Section: Profiles
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: profilesCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: profilesCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 12
                                        spacing: 8

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label {
                                                Layout.fillWidth: true
                                                text: qsTr("Profiles")
                                                font.pixelSize: 14
                                                font.weight: Font.DemiBold
                                            }
                                            Button {
                                                id: saveProfileBtn
                                                objectName: "saveProfileButton"
                                                flat: true
                                                Material.roundedScale: theme.radius
                                                text: qsTr("Save Current (S)")
                                                onClicked: profileDialog.open()
                                            }
                                        }

                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: backend.profiles
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    width: chipRow.implicitWidth + 14
                                                    height: 34
                                                    radius: Math.min(4, theme.radius)
                                                    color: theme.background
                                                    border.color: win.borderColor
                                                    border.width: 1

                                                    RowLayout {
                                                        id: chipRow
                                                        anchors.centerIn: parent
                                                        spacing: 6

                                                        Item {
                                                            Layout.preferredWidth: applyRow.implicitWidth + 4
                                                            Layout.preferredHeight: 30

                                                            RowLayout {
                                                                id: applyRow
                                                                anchors.centerIn: parent
                                                                spacing: 8

                                                                Rectangle {
                                                                    Layout.preferredWidth: 8
                                                                    Layout.preferredHeight: 8
                                                                    radius: 4
                                                                    color: modelData.effect === 0
                                                                           ? win.mutedColor
                                                                           : (modelData.effect === 1 || modelData.effect === 8
                                                                              ? theme.accent
                                                                              : modelData.primaryColor)
                                                                }

                                                                Label {
                                                                    text: modelData.name
                                                                    font.pixelSize: 12
                                                                }
                                                            }

                                                            MouseArea {
                                                                anchors.fill: parent
                                                                onClicked: backend.applyProfile(modelData.name)
                                                            }
                                                        }

                                                        Rectangle {
                                                            objectName: "deleteProfile_" + modelData.name
                                                            Layout.preferredWidth: 20
                                                            Layout.preferredHeight: 20
                                                            radius: Math.min(4, theme.radius)
                                                            color: deleteArea.containsMouse ? Qt.alpha(theme.colors.red, 0.18) : "transparent"

                                                            Label {
                                                                anchors.centerIn: parent
                                                                text: "×"
                                                                font.pixelSize: 13
                                                                color: deleteArea.containsMouse ? theme.colors.red : win.mutedColor
                                                            }

                                                            MouseArea {
                                                                id: deleteArea
                                                                anchors.fill: parent
                                                                hoverEnabled: true
                                                                onClicked: backend.deleteProfile(modelData.name)
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Page 1: Individual Hardware Device Studio, Effects, Theme Roles & Zone Sizing
                    Item {
                        Flickable {
                            anchors.fill: parent
                            contentWidth: width
                            contentHeight: devCol.implicitHeight + 48
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            ColumnLayout {
                                id: devCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 22
                                spacing: 14
                                visible: win.selectedDevice !== null

                                // Header
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        text: win.selectedDevice ? win.selectedDevice.name : ""
                                        font.pixelSize: 21
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        color: win.mutedColor
                                        font.pixelSize: 12
                                        wrapMode: Text.Wrap
                                        text: win.selectedDevice
                                              ? qsTr("%1 · %2 · %3 · %4 LEDs")
                                                    .arg(win.selectedDevice.vendor)
                                                    .arg(win.selectedDevice.transport)
                                                    .arg(win.selectedDevice.location)
                                                    .arg(win.formatNumber(win.selectedDevice.totalLeds))
                                              : ""
                                    }
                                }

                                // Hardware Write Error Banner
                                Rectangle {
                                    objectName: "deviceErrorBanner"
                                    visible: win.selectedDeviceError !== ""
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: devErrLabel.implicitHeight + 20
                                    radius: Math.min(4, theme.radius)
                                    color: Qt.alpha(theme.colors.red, 0.14)
                                    border.color: theme.colors.red
                                    border.width: 1

                                    Label {
                                        id: devErrLabel
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.margins: 12
                                        wrapMode: Text.Wrap
                                        font.pixelSize: 12
                                        color: theme.colors.red
                                        text: qsTr("Hardware write failed: %1").arg(win.selectedDeviceError)
                                    }
                                }

                                // Device Power & Sync Card
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: devCtrlCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: devCtrlCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 14
                                        spacing: 8

                                        RowLayout {
                                            Layout.fillWidth: true
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                Label { text: qsTr("Device Enabled"); font.weight: Font.Medium }
                                                Label {
                                                    text: qsTr("Turn off to keep this controller dark independently")
                                                    font.pixelSize: 12
                                                    color: win.mutedColor
                                                    wrapMode: Text.Wrap
                                                    Layout.fillWidth: true
                                                }
                                            }
                                            Switch {
                                                checked: win.selectedDevice ? win.selectedDevice.enabled : true
                                                onToggled: if (win.selectedDevice) backend.setDeviceEnabled(win.selectedDevice.id, checked)
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                Label { text: qsTr("Sync with All Devices"); font.weight: Font.Medium }
                                                Label {
                                                    text: (win.selectedDevice && win.selectedDevice.syncWithGlobal && backend.themeSymphony)
                                                          ? qsTr("Theme Symphony auto-role: %1 (%2)")
                                                                .arg(win.effectTitleByKey(win.selectedDevice.symphonyEffectKey))
                                                                .arg(win.roleLabel(win.selectedDevice.symphonyRole))
                                                          : qsTr("Follow global mode, or turn off to pick a custom effect for this component")
                                                    font.pixelSize: 12
                                                    color: win.mutedColor
                                                    wrapMode: Text.Wrap
                                                    Layout.fillWidth: true
                                                }
                                            }
                                            Switch {
                                                objectName: "deviceSyncSwitch"
                                                checked: win.selectedDevice ? win.selectedDevice.syncWithGlobal : true
                                                onToggled: if (win.selectedDevice) backend.setDeviceSync(win.selectedDevice.id, checked)
                                            }
                                        }
                                    }
                                }

                                // Per-Component Lighting Effect & Color Source Card
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: devEffectCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: devEffectCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 14
                                        spacing: 10

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label {
                                                Layout.fillWidth: true
                                                text: qsTr("Component Effect & Colors")
                                                font.pixelSize: 14
                                                font.weight: Font.DemiBold
                                            }

                                            Button {
                                                visible: win.selectedCategoryCount > 1 && win.selectedDevice !== null
                                                flat: true
                                                Material.roundedScale: theme.radius
                                                text: qsTr("Apply to all %1").arg(win.selectedDevice ? win.categoryLabel(win.selectedDevice.category) : "")
                                                onClicked: if (win.selectedDevice) backend.applyDeviceSettingsToCategory(win.selectedDevice.id)
                                            }
                                        }

                                        // Component Effect chips (clicking any chip immediately customizes this device!)
                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 6

                                            Repeater {
                                                model: win.deviceEffectCatalog
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    readonly property bool active: win.selectedDevice !== null
                                                                                   && win.selectedDevice.effectiveEffect === modelData.id
                                                    width: devEffLbl.implicitWidth + 18
                                                    height: 30
                                                    radius: Math.min(4, theme.radius)
                                                    color: active ? theme.accent : theme.background
                                                    border.color: active ? theme.accent : win.borderColor
                                                    border.width: 1

                                                    Label {
                                                        id: devEffLbl
                                                        anchors.centerIn: parent
                                                        text: modelData.title
                                                        font.pixelSize: 12
                                                        font.weight: active ? Font.DemiBold : Font.Normal
                                                        color: active ? theme.accentForeground : theme.foreground
                                                    }

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: if (win.selectedDevice) backend.setDeviceEffect(win.selectedDevice.id, modelData.id)
                                                    }
                                                }
                                            }
                                        }

                                        // Color source: Current Theme (Live) vs Custom Colors
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Label {
                                                text: qsTr("Color Source")
                                                font.weight: Font.Medium
                                            }

                                            Item { Layout.fillWidth: true }

                                            Rectangle {
                                                readonly property bool isTheme: win.selectedDevice === null || win.selectedDevice.colorSource === "theme"
                                                Layout.preferredHeight: 26
                                                Layout.preferredWidth: devThemeSrcLbl.implicitWidth + 16
                                                radius: Math.min(4, theme.radius)
                                                color: isTheme ? theme.accent : theme.background
                                                border.color: isTheme ? theme.accent : win.borderColor
                                                border.width: 1
                                                Label {
                                                    id: devThemeSrcLbl
                                                    anchors.centerIn: parent
                                                    text: qsTr("Current Theme")
                                                    font.pixelSize: 12
                                                    font.weight: Font.Medium
                                                    color: parent.isTheme ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: if (win.selectedDevice) backend.setDeviceColorSource(win.selectedDevice.id, "theme")
                                                }
                                            }

                                            Rectangle {
                                                readonly property bool isCustom: win.selectedDevice !== null && win.selectedDevice.colorSource === "custom"
                                                Layout.preferredHeight: 26
                                                Layout.preferredWidth: devCustomSrcLbl.implicitWidth + 16
                                                radius: Math.min(4, theme.radius)
                                                color: isCustom ? theme.accent : theme.background
                                                border.color: isCustom ? theme.accent : win.borderColor
                                                border.width: 1
                                                Label {
                                                    id: devCustomSrcLbl
                                                    anchors.centerIn: parent
                                                    text: qsTr("Custom Colors")
                                                    font.pixelSize: 12
                                                    font.weight: Font.Medium
                                                    color: parent.isCustom ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: if (win.selectedDevice) backend.setDeviceColorSource(win.selectedDevice.id, "custom")
                                                }
                                            }
                                        }

                                        // Dynamic per-component active color stops (default 2; user can add or remove)
                                        Flow {
                                            visible: win.selectedDevice !== null
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: win.selectedDevice ? win.selectedDevice.activeColors : []
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    readonly property int totalStops: win.selectedDevice ? win.selectedDevice.activeColors.length : 0
                                                    readonly property bool selected: Math.min(win.selectedDeviceColorIndex, Math.max(0, totalStops - 1)) === modelData.index
                                                    width: devStopRow.implicitWidth + 14
                                                    height: 30
                                                    radius: Math.min(4, theme.radius)
                                                    color: selected ? win.selectionColor : theme.background
                                                    border.color: selected ? theme.accent : win.borderColor
                                                    border.width: selected ? 2 : 1

                                                    RowLayout {
                                                        id: devStopRow
                                                        anchors.centerIn: parent
                                                        spacing: 6

                                                        Item {
                                                            Layout.preferredWidth: devStopInner.implicitWidth + 2
                                                            Layout.preferredHeight: 24

                                                            RowLayout {
                                                                id: devStopInner
                                                                anchors.centerIn: parent
                                                                spacing: 6

                                                                Rectangle {
                                                                    Layout.preferredWidth: 11
                                                                    Layout.preferredHeight: 11
                                                                    radius: 6
                                                                    color: modelData.hex
                                                                    border.color: win.borderColor
                                                                    border.width: 1
                                                                }

                                                                Label {
                                                                    text: (win.selectedDevice && win.selectedDevice.colorSource === "theme")
                                                                          ? win.themeKeyLabel(modelData.key)
                                                                          : modelData.hex
                                                                    font.pixelSize: 12
                                                                    font.weight: selected ? Font.DemiBold : Font.Normal
                                                                }
                                                            }

                                                            MouseArea {
                                                                anchors.fill: parent
                                                                onClicked: win.selectedDeviceColorIndex = modelData.index
                                                            }
                                                        }

                                                        Rectangle {
                                                            visible: totalStops > 1
                                                            Layout.preferredWidth: 18
                                                            Layout.preferredHeight: 18
                                                            radius: Math.min(4, theme.radius)
                                                            color: rmDevColArea.containsMouse ? Qt.alpha(theme.colors.red, 0.18) : "transparent"

                                                            Label {
                                                                anchors.centerIn: parent
                                                                text: "×"
                                                                font.pixelSize: 13
                                                                color: rmDevColArea.containsMouse ? theme.colors.red : win.mutedColor
                                                            }

                                                            MouseArea {
                                                                id: rmDevColArea
                                                                anchors.fill: parent
                                                                hoverEnabled: true
                                                                onClicked: {
                                                                    if (!win.selectedDevice)
                                                                        return
                                                                    backend.removeDeviceColor(win.selectedDevice.id, modelData.index)
                                                                    if (win.selectedDeviceColorIndex > 0 && win.selectedDeviceColorIndex >= totalStops - 1)
                                                                        win.selectedDeviceColorIndex = Math.max(0, totalStops - 2)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }

                                            Rectangle {
                                                objectName: "addDeviceColorButton"
                                                visible: win.selectedDevice !== null && win.selectedDevice.activeColors.length < 8
                                                width: addDevColLbl.implicitWidth + 16
                                                height: 30
                                                radius: Math.min(4, theme.radius)
                                                color: "transparent"
                                                border.color: win.borderColor
                                                border.width: 1

                                                Label {
                                                    id: addDevColLbl
                                                    anchors.centerIn: parent
                                                    text: qsTr("+ Add Color")
                                                    font.pixelSize: 12
                                                    font.weight: Font.Medium
                                                    color: theme.accent
                                                }

                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: {
                                                        if (!win.selectedDevice)
                                                            return
                                                        const nextIdx = win.selectedDevice.activeColors.length
                                                        backend.addDeviceColor(win.selectedDevice.id, "")
                                                        win.selectedDeviceColorIndex = nextIdx
                                                    }
                                                }
                                            }
                                        }

                                        // Swatches to pick color for the selected device stop
                                        Flow {
                                            visible: win.selectedDevice !== null
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: (win.selectedDevice && win.selectedDevice.colorSource === "theme")
                                                       ? backend.availableThemeColors
                                                       : backend.themePaletteSwatches
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    readonly property bool selected: win.activeDeviceSwatchHex === modelData.hex
                                                    width: 28
                                                    height: 28
                                                    radius: Math.min(4, theme.radius)
                                                    color: modelData.hex
                                                    border.color: selected ? theme.foreground : win.borderColor
                                                    border.width: selected ? 2 : 1

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: {
                                                            if (!win.selectedDevice)
                                                                return
                                                            const stops = win.selectedDevice.activeColors
                                                            const idx = Math.max(0, Math.min(stops.length - 1, win.selectedDeviceColorIndex))
                                                            if (win.selectedDevice.colorSource === "theme")
                                                                backend.setDeviceColorAt(win.selectedDevice.id, idx, modelData.key)
                                                            else
                                                                backend.setDeviceColorAt(win.selectedDevice.id, idx, modelData.hex)
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Custom hex input for selected device stop
                                        RowLayout {
                                            visible: win.selectedDevice !== null && win.selectedDevice.colorSource === "custom"
                                            Layout.fillWidth: true
                                            spacing: 10

                                            Rectangle {
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                radius: Math.min(4, theme.radius)
                                                color: win.activeDeviceSwatchHex
                                                border.color: win.borderColor
                                                border.width: 1
                                            }
                                            TextField {
                                                id: deviceHexField
                                                objectName: "deviceHexField"
                                                Layout.preferredWidth: 150
                                                placeholderText: qsTr("Device Hex Color")
                                                Material.roundedScale: theme.radius
                                                onEditingFinished: {
                                                    if (!win.selectedDevice)
                                                        return
                                                    const stops = win.selectedDevice.activeColors
                                                    const idx = Math.max(0, Math.min(stops.length - 1, win.selectedDeviceColorIndex))
                                                    backend.setDeviceColorAt(win.selectedDevice.id, idx, text)
                                                }
                                                onAccepted: focus = false
                                            }
                                            Binding {
                                                target: deviceHexField
                                                property: "text"
                                                value: win.activeDeviceSwatchHex
                                                when: !deviceHexField.activeFocus
                                            }
                                        }

                                        // Per-component animation speed
                                        RowLayout {
                                            visible: win.selectedDevice !== null && !win.selectedDevice.syncWithGlobal
                                            Layout.fillWidth: true
                                            Label {
                                                Layout.preferredWidth: 110
                                                text: qsTr("Speed")
                                                font.weight: Font.Medium
                                            }
                                            Slider {
                                                Layout.fillWidth: true
                                                from: 1
                                                to: 100
                                                stepSize: 1
                                                value: win.selectedDevice ? win.selectedDevice.deviceSpeed : 50
                                                onMoved: if (win.selectedDevice) backend.setDeviceSpeed(win.selectedDevice.id, Math.round(value))
                                            }
                                            Label {
                                                Layout.preferredWidth: 48
                                                horizontalAlignment: Text.AlignRight
                                                text: qsTr("%1%").arg(win.formatNumber(win.selectedDevice ? win.selectedDevice.deviceSpeed : 50))
                                                color: win.mutedColor
                                            }
                                        }
                                    }
                                }

                                // Auto-configured Zones Card
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: zonesCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.surfaceColor
                                    border.color: win.borderColor
                                    border.width: 1

                                    ColumnLayout {
                                        id: zonesCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 14
                                        spacing: 10

                                        Label {
                                            text: qsTr("Zones & LED Counts")
                                            font.pixelSize: 14
                                            font.weight: Font.DemiBold
                                        }

                                        Repeater {
                                            model: win.selectedDevice ? win.selectedDevice.zones : []
                                            delegate: RowLayout {
                                                required property var modelData
                                                Layout.fillWidth: true
                                                spacing: 12

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 1
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.name
                                                        font.weight: Font.Medium
                                                        elide: Text.ElideRight
                                                    }
                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.resizable
                                                              ? qsTr("Auto-configured · %1–%2 LEDs")
                                                                    .arg(win.formatNumber(modelData.minLeds))
                                                                    .arg(win.formatNumber(modelData.maxLeds))
                                                              : qsTr("Fixed · %1 LEDs").arg(win.formatNumber(modelData.ledCount))
                                                        font.pixelSize: 11
                                                        color: win.mutedColor
                                                        elide: Text.ElideRight
                                                    }
                                                }

                                                Item { Layout.fillWidth: true }

                                                SpinBox {
                                                    objectName: "zoneSpinBox_" + modelData.index
                                                    visible: modelData.resizable
                                                    from: modelData.minLeds
                                                    to: modelData.maxLeds
                                                    value: modelData.ledCount
                                                    editable: true
                                                    onValueModified: {
                                                        if (win.selectedDevice)
                                                            backend.resizeDeviceZone(win.selectedDevice.id, modelData.index, value)
                                                    }
                                                }

                                                Label {
                                                    visible: !modelData.resizable
                                                    text: win.formatNumber(modelData.ledCount)
                                                    font.weight: Font.Medium
                                                    color: win.mutedColor
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Save Profile Dialog
    Dialog {
        id: profileDialog
        objectName: "profileDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Save Lighting Profile")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }
        onOpened: {
            profileNameField.text = ""
            profileNameField.forceActiveFocus()
        }
        onAccepted: {
            if (profileNameField.text.trim() !== "")
                backend.saveProfile(profileNameField.text.trim())
        }

        ColumnLayout {
            implicitWidth: 340
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: profileNameField
                objectName: "profileNameField"
                Layout.fillWidth: true
                Layout.preferredWidth: 340
                placeholderText: qsTr("Profile name")
                Material.roundedScale: theme.radius
                onAccepted: {
                    if (text.trim().length > 0)
                        profileDialog.accept()
                }
            }
        }

        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            background: Item {}

            Button {
                flat: true
                Material.roundedScale: theme.radius
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: profileDialog.reject()
            }

            Button {
                id: profileSaveConfirmButton
                objectName: "profileSaveConfirmButton"
                highlighted: true
                enabled: profileNameField.text.trim().length > 0
                Material.roundedScale: theme.radius
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                onClicked: profileDialog.accept()
                contentItem: Label {
                    text: qsTr("Save")
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: profileSaveConfirmButton.enabled ? theme.accentForeground : win.mutedColor
                    font.weight: Font.Medium
                }
            }
        }
    }

    // Hardware Diagnostics Dialog
    Dialog {
        id: diagDialog
        objectName: "diagDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Hardware Diagnostics")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 500
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                visible: backend.diagnostics.length === 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.mutedColor
                text: qsTr("All detected controllers are healthy and accessible.")
            }

            ScrollView {
                visible: backend.diagnostics.length > 0
                Layout.preferredWidth: 500
                Layout.preferredHeight: Math.min(360, diagListCol.implicitHeight + 4)
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    id: diagListCol
                    width: 492
                    spacing: 10

                    Repeater {
                        model: backend.diagnostics
                        delegate: Rectangle {
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: diagRowCol.implicitHeight + 20
                            radius: Math.min(4, theme.radius)
                            color: win.surfaceColor
                            border.color: modelData.severity === "info"
                                          ? win.borderColor
                                          : win.severityColor(modelData.severity)
                            border.width: 1

                            ColumnLayout {
                                id: diagRowCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Rectangle {
                                        Layout.preferredWidth: 8
                                        Layout.preferredHeight: 8
                                        radius: 4
                                        color: win.severityColor(modelData.severity)
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: modelData.source
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: modelData.message
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: modelData.hint !== ""
                                    text: modelData.hint
                                    font.pixelSize: 11
                                    color: win.mutedColor
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }
                }
            }
        }

        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            background: Item {}

            Button {
                flat: true
                Material.roundedScale: theme.radius
                text: qsTr("Close")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: diagDialog.close()
            }
        }
    }

    // Keyboard Shortcuts Overlay (?)
    Popup {
        id: helpPopup
        objectName: "helpPopup"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard Shortcuts")
                font.pixelSize: 16
                font.weight: Font.DemiBold
            }

            GridLayout {
                columns: 2
                columnSpacing: 28
                rowSpacing: 8

                Label { text: "Space"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Toggle Lights Off / On") }

                Label { text: "T"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Sync with Omarchy theme") }

                Label { text: "1 – 9"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Switch lighting mode") }

                Label { text: "Up / Down"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Select All Devices or a controller") }

                Label { text: "R"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Rescan hardware") }

                Label { text: "S"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Save current lighting profile") }

                Label { text: "D"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Open hardware diagnostics") }

                Label { text: "?"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Show or hide the shortcuts") }

                Label { text: "Q"; font.weight: Font.DemiBold; color: theme.accent }
                Label { text: qsTr("Quit") }
            }
        }
    }
}
