import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1060
    height: 700
    minimumWidth: 760
    minimumHeight: 520
    visible: true
    title: "OmaRGB"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color surfaceColor: theme.colors.lighter_background || (theme.light ? Qt.darker(theme.background, 1.05) : Qt.lighter(theme.background, 1.12))
    readonly property color borderColor: theme.colors.selection || (theme.light ? "#D0D0D6" : "#2D303E")
    readonly property color mutedColor: theme.colors.muted || theme.colors.dark_foreground || Qt.alpha(theme.foreground, 0.65)
    readonly property bool typing: profileDialog.opened
                                   || primaryHexField.activeFocus
                                   || secondaryHexField.activeFocus
                                   || deviceHexField.activeFocus

    readonly property var selectedDevice: (backend.selectedDeviceIndex > 0
                                           && backend.selectedDeviceIndex <= backend.devices.length)
                                          ? backend.devices[backend.selectedDeviceIndex - 1]
                                          : null

    readonly property var effectCatalog: [
        { id: 0, key: "1", title: qsTr("Lights Off"), subtitle: qsTr("Blackout all synced LEDs"), animated: false, dualColor: false, singleColor: false },
        { id: 1, key: "2", title: qsTr("Omarchy Theme"), subtitle: qsTr("Follow desktop colors live"), animated: false, dualColor: false, singleColor: false },
        { id: 2, key: "3", title: qsTr("Static"), subtitle: qsTr("Solid synchronized color"), animated: false, dualColor: false, singleColor: true },
        { id: 3, key: "4", title: qsTr("Breathing"), subtitle: qsTr("Smooth pulsing glow"), animated: true, dualColor: false, singleColor: true },
        { id: 4, key: "5", title: qsTr("Rainbow Wave"), subtitle: qsTr("Flowing spectrum sweep"), animated: true, dualColor: false, singleColor: false },
        { id: 5, key: "6", title: qsTr("Spectrum Cycle"), subtitle: qsTr("Full-system color cycle"), animated: true, dualColor: false, singleColor: false },
        { id: 6, key: "7", title: qsTr("Color Shift"), subtitle: qsTr("Crossfade two colors"), animated: true, dualColor: true, singleColor: true },
        { id: 7, key: "8", title: qsTr("Runway"), subtitle: qsTr("Dual-color flowing chase"), animated: true, dualColor: true, singleColor: true }
    ]

    readonly property var activeEffectInfo: effectCatalog[Math.max(0, Math.min(effectCatalog.length - 1, backend.activeEffect))]

    function categoryLabel(cat) {
        if (cat === "motherboard") return qsTr("Motherboard")
        if (cat === "gpu") return qsTr("Graphics Card")
        if (cat === "memory") return qsTr("Memory")
        if (cat === "fanhub") return qsTr("Fan Hub")
        if (cat === "cooler") return qsTr("Cooler")
        if (cat === "systemled") return qsTr("System LED")
        return qsTr("Lighting")
    }

    function formatNumber(n) {
        void translator.language
        return Number(n).toLocaleString(Qt.locale(), "f", 0)
    }

    // Keyboard-first shortcuts (all disabled while typing in any field or dialog).
    Shortcut { sequence: "Space"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.toggleLights() }
    Shortcut { sequence: "T"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.enableThemeSync() }
    Shortcut { sequence: "R"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.scanHardware() }
    Shortcut { sequence: "S"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: profileDialog.open() }
    Shortcut { sequence: "D"; enabled: !win.typing && !helpPopup.opened; onActivated: diagDialog.opened ? diagDialog.close() : diagDialog.open() }
    Shortcut { sequence: "Up"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.selectedDeviceIndex = Math.max(0, backend.selectedDeviceIndex - 1) }
    Shortcut { sequence: "Down"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.selectedDeviceIndex = Math.min(backend.deviceCount, backend.selectedDeviceIndex + 1) }
    Shortcut { sequence: "1"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(0) }
    Shortcut { sequence: "2"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(1) }
    Shortcut { sequence: "3"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(2) }
    Shortcut { sequence: "4"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(3) }
    Shortcut { sequence: "5"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(4) }
    Shortcut { sequence: "6"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(5) }
    Shortcut { sequence: "7"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(6) }
    Shortcut { sequence: "8"; enabled: !win.typing && !helpPopup.opened && !diagDialog.opened; onActivated: backend.setEffect(7) }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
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
                        color: backend.lightsOn ? (backend.themeSync ? theme.accent : backend.primaryColor) : win.mutedColor
                    }

                    Label {
                        text: "OmaRGB"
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
                            anchors.centerIn: parent
                            font.pixelSize: 12
                            color: win.mutedColor
                            text: backend.scanning
                                  ? qsTr("Scanning...")
                                  : qsTr("%1 · %2 LEDs").arg(backend.statusText).arg(win.formatNumber(backend.totalLeds))
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Button {
                        id: themeSyncButton
                        objectName: "themeSyncButton"
                        highlighted: backend.themeSync
                        Material.roundedScale: theme.radius
                        onClicked: backend.enableThemeSync()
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
                        highlighted: backend.lightsOn && !backend.themeSync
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
                        onClicked: helpPopup.open()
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
                    Layout.preferredWidth: 295
                    Layout.fillHeight: true
                    color: win.surfaceColor

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 6

                        // All Devices (Synced) pinned row
                        Rectangle {
                            id: allDevicesRow
                            objectName: "allDevicesRow"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 54
                            radius: Math.min(4, theme.radius)
                            color: backend.selectedDeviceIndex === 0 ? theme.colors.selection : "transparent"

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
                                onClicked: backend.selectedDeviceIndex = 0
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
                                    width: ListView.view.width
                                    height: 58
                                    radius: Math.min(4, theme.radius)
                                    color: backend.selectedDeviceIndex === (index + 1) ? theme.colors.selection : "transparent"

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 12
                                        anchors.rightMargin: 10
                                        spacing: 10

                                        Rectangle {
                                            Layout.preferredWidth: 10
                                            Layout.preferredHeight: 10
                                            radius: 5
                                            color: modelData.enabled && backend.lightsOn
                                                   ? modelData.previewColor
                                                   : win.mutedColor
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
                                                text: qsTr("%1 · %2 LEDs")
                                                      .arg(win.categoryLabel(modelData.category))
                                                      .arg(win.formatNumber(modelData.totalLeds))
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }

                                        Label {
                                            visible: !modelData.enabled || !modelData.syncWithGlobal
                                            text: !modelData.enabled ? qsTr("Off") : qsTr("Custom")
                                            font.pixelSize: 11
                                            color: !modelData.enabled ? win.mutedColor : theme.accent
                                        }
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: backend.selectedDeviceIndex = index + 1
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
                            border.color: win.borderColor
                            border.width: 1

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                spacing: 8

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

                    // Page 0: Global Synchronized Lighting & Effects
                    Item {
                        Flickable {
                            anchors.fill: parent
                            contentWidth: width
                            contentHeight: globalCol.implicitHeight + 48
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            ColumnLayout {
                                id: globalCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 18
                                spacing: 12

                                // Section: Effects
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Label {
                                        text: qsTr("Lighting Mode")
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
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
                                                Layout.preferredHeight: 62
                                                radius: theme.radius
                                                color: active ? theme.accent : win.surfaceColor
                                                border.color: active ? theme.accent : win.borderColor
                                                border.width: 1

                                                ColumnLayout {
                                                    anchors.fill: parent
                                                    anchors.margins: 10
                                                    spacing: 2

                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: modelData.title
                                                            font.pixelSize: 13
                                                            font.weight: Font.DemiBold
                                                            color: active ? theme.accentForeground : theme.foreground
                                                            elide: Text.ElideRight
                                                        }
                                                        Label {
                                                            text: modelData.key
                                                            font.pixelSize: 11
                                                            color: active ? theme.accentForeground : win.mutedColor
                                                            opacity: active ? 0.85 : 0.7
                                                        }
                                                    }

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.subtitle
                                                        font.pixelSize: 11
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

                                // Section: Colors & Live Omarchy Palette Swatches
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
                                            Label {
                                                Layout.fillWidth: true
                                                text: backend.themeSync
                                                      ? qsTr("Live Omarchy Theme Palette")
                                                      : qsTr("Colors & Palette")
                                                font.pixelSize: 14
                                                font.weight: Font.DemiBold
                                            }
                                            Label {
                                                visible: backend.themeSync
                                                text: qsTr("Auto-syncing with colors.toml")
                                                font.pixelSize: 12
                                                color: theme.accent
                                            }
                                        }

                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Repeater {
                                                model: backend.themePaletteSwatches
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    width: 34
                                                    height: 34
                                                    radius: Math.min(4, theme.radius)
                                                    color: modelData.hex
                                                    border.color: backend.primaryColor === modelData.hex
                                                                  ? theme.foreground
                                                                  : win.borderColor
                                                    border.width: backend.primaryColor === modelData.hex ? 2 : 1

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        onClicked: backend.setPrimaryColor(modelData.hex)
                                                    }
                                                }
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 16

                                            RowLayout {
                                                spacing: 8
                                                Rectangle {
                                                    Layout.preferredWidth: 26
                                                    Layout.preferredHeight: 26
                                                    radius: Math.min(4, theme.radius)
                                                    color: backend.themeSync ? theme.accent : backend.primaryColor
                                                    border.color: win.borderColor
                                                    border.width: 1
                                                }
                                                TextField {
                                                    id: primaryHexField
                                                    objectName: "primaryHexField"
                                                    Layout.preferredWidth: 140
                                                    placeholderText: qsTr("Primary Hex")
                                                    text: backend.themeSync ? String(theme.accent).toUpperCase() : backend.primaryColor
                                                    Material.roundedScale: theme.radius
                                                    onEditingFinished: backend.setPrimaryColor(text)
                                                    onAccepted: {
                                                        backend.setPrimaryColor(text)
                                                        focus = false
                                                    }
                                                }
                                            }

                                            RowLayout {
                                                visible: win.activeEffectInfo.dualColor
                                                spacing: 8
                                                Rectangle {
                                                    Layout.preferredWidth: 26
                                                    Layout.preferredHeight: 26
                                                    radius: Math.min(4, theme.radius)
                                                    color: backend.secondaryColor
                                                    border.color: win.borderColor
                                                    border.width: 1
                                                }
                                                TextField {
                                                    id: secondaryHexField
                                                    objectName: "secondaryHexField"
                                                    Layout.preferredWidth: 140
                                                    placeholderText: qsTr("Secondary Hex")
                                                    text: backend.secondaryColor
                                                    Material.roundedScale: theme.radius
                                                    onEditingFinished: backend.setSecondaryColor(text)
                                                    onAccepted: {
                                                        backend.setSecondaryColor(text)
                                                        focus = false
                                                    }
                                                }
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
                                                    width: chipRow.implicitWidth + 18
                                                    height: 34
                                                    radius: Math.min(4, theme.radius)
                                                    color: theme.background
                                                    border.color: win.borderColor
                                                    border.width: 1

                                                    RowLayout {
                                                        id: chipRow
                                                        anchors.centerIn: parent
                                                        spacing: 8

                                                        Rectangle {
                                                            Layout.preferredWidth: 8
                                                            Layout.preferredHeight: 8
                                                            radius: 4
                                                            color: modelData.effect === 0
                                                                   ? win.mutedColor
                                                                   : (modelData.effect === 1 ? theme.accent : modelData.primaryColor)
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
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Page 1: Individual Hardware Device Inspector & Zone Sizing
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
                                anchors.margins: 24
                                spacing: 18
                                visible: win.selectedDevice !== null

                                // Header
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        text: win.selectedDevice ? win.selectedDevice.name : ""
                                        font.pixelSize: 22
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

                                // Device Power & Sync Card
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: devCtrlCol.implicitHeight + 28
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
                                        spacing: 10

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
                                                    text: qsTr("Follow global effects and Omarchy theme colors")
                                                    font.pixelSize: 12
                                                    color: win.mutedColor
                                                    wrapMode: Text.Wrap
                                                    Layout.fillWidth: true
                                                }
                                            }
                                            Switch {
                                                checked: win.selectedDevice ? win.selectedDevice.syncWithGlobal : true
                                                onToggled: if (win.selectedDevice) backend.setDeviceSync(win.selectedDevice.id, checked)
                                            }
                                        }

                                        RowLayout {
                                            visible: win.selectedDevice !== null && !win.selectedDevice.syncWithGlobal
                                            Layout.fillWidth: true
                                            spacing: 10

                                            Rectangle {
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                radius: Math.min(4, theme.radius)
                                                color: win.selectedDevice ? win.selectedDevice.customColor : "#FF00FF"
                                                border.color: win.borderColor
                                                border.width: 1
                                            }

                                            TextField {
                                                id: deviceHexField
                                                Layout.preferredWidth: 160
                                                placeholderText: qsTr("Device Hex Color")
                                                text: win.selectedDevice ? win.selectedDevice.customColor : ""
                                                Material.roundedScale: theme.radius
                                                onEditingFinished: if (win.selectedDevice) backend.setDeviceCustomColor(win.selectedDevice.id, text)
                                                onAccepted: {
                                                    if (win.selectedDevice)
                                                        backend.setDeviceCustomColor(win.selectedDevice.id, text)
                                                    focus = false
                                                }
                                            }
                                        }
                                    }
                                }

                                // Auto-configured Zones Card
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: zonesCol.implicitHeight + 28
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
        standardButtons: Dialog.Ok | Dialog.Cancel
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
                onAccepted: profileDialog.accept()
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
        standardButtons: Dialog.Close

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

            Repeater {
                model: backend.diagnostics
                delegate: Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 500
                    implicitHeight: diagRowCol.implicitHeight + 20
                    radius: Math.min(4, theme.radius)
                    color: win.surfaceColor
                    border.color: win.borderColor
                    border.width: 1

                    ColumnLayout {
                        id: diagRowCol
                        x: 12
                        y: 10
                        width: parent.width - 24
                        spacing: 4

                        Label {
                            Layout.fillWidth: true
                            text: modelData.source
                            font.weight: Font.DemiBold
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

                Label { text: "1 – 8"; font.weight: Font.DemiBold; color: theme.accent }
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
