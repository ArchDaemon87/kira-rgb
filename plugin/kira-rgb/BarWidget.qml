import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "local.kira-rgb"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  readonly property string home: Quickshell.env("HOME") || ""
  readonly property string kiraBin: "kira-rgb"
  readonly property int chipRadius: Math.min(4, Style.cornerRadius)
  readonly property color onAccentColor: {
    var c = Commons.Color.accent
    var lin = function(v) { return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4) }
    var lum = 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b)
    return lum > 0.179 ? "#000000" : "#ffffff"
  }

  property bool popupOpen: false
  property bool lightsOn: true
  property string effectKey: "symphony"
  property int brightness: 100
  property int deviceCount: 0
  property int totalLeds: 0
  property bool hasWriteErrors: false
  property string themeAccentHex: ""
  property string themeSecondaryHex: ""
  property string themeTertiaryHex: ""
  property var deviceItems: []

  function close() { popupOpen = false }

  function safePlain(raw, maxLen) {
    var s = String(raw || "").replace(/[<>]/g, "").trim()
    return s.length > maxLen ? s.slice(0, maxLen) : s
  }

  function safeHex(raw, fallback) {
    var s = String(raw || "").trim()
    return /^#[0-9a-fA-F]{6}$/.test(s) ? s : fallback
  }

  function effectTitle(key) {
    var k = String(key || "off")
    if (k === "symphony") return strings.t("effect.symphony")
    if (k === "theme")    return strings.t("effect.theme")
    if (k === "off")      return strings.t("effect.off")
    if (k === "static")   return strings.t("effect.static")
    if (k === "breathing") return strings.t("effect.breathing")
    if (k === "gradient") return strings.t("effect.gradient")
    if (k === "comet")    return strings.t("effect.comet")
    if (k === "rain")     return strings.t("effect.rain")
    if (k === "starry")   return strings.t("effect.starry")
    if (k === "aurora")   return strings.t("effect.aurora")
    if (k === "visor")    return strings.t("effect.visor")
    if (k === "marquee")  return strings.t("effect.marquee")
    if (k === "runway")   return strings.t("effect.runway")
    if (k === "shift")    return strings.t("effect.shift")
    if (k === "plasma")   return strings.t("effect.plasma")
    if (k === "rainbow")  return strings.t("effect.rainbow")
    if (k === "spectrum") return strings.t("effect.spectrum")
    return strings.t("effect.static")
  }

  function parseStatus(content) {
    try {
      var obj = JSON.parse(content)
      if (!obj || typeof obj !== "object") return
      root.lightsOn = Boolean(obj.lightsOn)
      root.effectKey = root.safePlain(obj.effect || "off", 32)
      root.brightness = Math.max(0, Math.min(100, Number(obj.brightness || 0)))
      root.deviceCount = Math.max(0, Math.min(64, Number(obj.deviceCount || 0)))
      root.totalLeds = Math.max(0, Math.min(100000, Number(obj.totalLeds || 0)))
      root.hasWriteErrors = obj.writeOk === false
      root.themeAccentHex = root.safeHex(obj.themeAccent, "")
      root.themeSecondaryHex = root.safeHex(obj.themeSecondary, "")
      root.themeTertiaryHex = root.safeHex(obj.themeTertiary, "")

      var list = []
      if (Array.isArray(obj.devices)) {
        var lim = Math.min(obj.devices.length, 16)
        for (var i = 0; i < lim; i++) {
          var d = obj.devices[i]
          if (!d || typeof d !== "object") continue
          list.push({
            id: root.safePlain(d.id, 96),
            name: root.safePlain(d.name, 48),
            effectKey: root.safePlain(d.effectiveEffectKey || d.deviceEffectKey || "off", 32),
            devEnabled: Boolean(d.enabled),
            previewColor: root.safeHex(d.previewColor, "#65F5D4")
          })
        }
      }
      root.deviceItems = list
    } catch (e) {
      // Ignore partial writes; FileView reloads cleanly on atomic commit.
    }
  }

  function runKira(args) {
    if (cmdProc.running)
      cmdProc.running = false
    cmdProc.command = [root.kiraBin].concat(args)
    cmdProc.running = true
  }

  function openStudio() {
    root.popupOpen = false
    if (!guiProc.running) {
      guiProc.command = [root.kiraBin, "open"]
      guiProc.running = true
    }
  }

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  FileView {
    id: statusFile
    path: root.home + "/.local/state/kira-rgb/status.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: root.parseStatus(text())
  }

  Process {
    id: cmdProc
    command: [root.kiraBin, "status"]
    onExited: statusFile.reload()
  }

  Process {
    id: guiProc
    command: [root.kiraBin, "open"]
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.lightsOn ? "\u{F06E8}" : "\u{F0E50}"
    active: root.hasWriteErrors
    tooltipText: root.lightsOn
                 ? strings.t("tooltip.on").arg(root.effectTitle(root.effectKey)).arg(Commons.I18n.formatNumber(root.brightness))
                 : strings.t("tooltip.off")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.runKira(["toggle"])
      } else if (mouseButton === Qt.MiddleButton) {
        root.openStudio()
      } else {
        statusFile.reload()
        root.popupOpen = !root.popupOpen
      }
    }
    onWheelMoved: function(delta) {
      var step = delta > 0 ? 10 : -10
      var nextVal = Math.max(0, Math.min(100, root.brightness + step))
      if (nextVal !== root.brightness) {
        root.brightness = nextVal
        root.runKira(["brightness", String(nextVal)])
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(330))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(10)

      // Header row: title, live device count, and power toggle pill
      RowLayout {
        width: parent.width
        spacing: Style.space(8)

        Rectangle {
          Layout.preferredWidth: Style.space(10)
          Layout.preferredHeight: Style.space(10)
          radius: Style.space(5)
          color: root.hasWriteErrors
                 ? Commons.Color.urgent
                 : (root.lightsOn ? (root.themeAccentHex || Commons.Color.accent) : Qt.alpha(Commons.Color.popups.text, 0.35))
        }

        Column {
          Layout.fillWidth: true
          spacing: Style.space(1)

          Text {
            textFormat: Text.PlainText
            text: "Kira-RGB"
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.subtitle
            font.bold: true
          }

          Text {
            textFormat: Text.PlainText
            text: root.lightsOn
                  ? strings.tn("header.summary", root.deviceCount)
                        .arg(Commons.I18n.formatNumber(root.deviceCount))
                        .arg(Commons.I18n.formatNumber(root.totalLeds))
                  : strings.t("header.off")
            color: Qt.alpha(Commons.Color.popups.text, 0.65)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            elide: Text.ElideRight
            width: parent.width
          }
        }

        Rectangle {
          Layout.preferredHeight: Style.space(26)
          Layout.preferredWidth: toggleTxt.implicitWidth + Style.space(16)
          radius: root.chipRadius
          color: root.lightsOn ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.12)

          Text {
            id: toggleTxt
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: root.lightsOn ? strings.t("action.lightsOff") : strings.t("action.lightsOn")
            color: root.lightsOn ? root.onAccentColor : Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            font.bold: true
          }

          MouseArea {
            anchors.fill: parent
            onClicked: root.runKira(["toggle"])
          }
        }
      }

      // Theme sync quick mode row
      RowLayout {
        width: parent.width
        spacing: Style.space(6)

        Repeater {
          model: [
            { key: "symphony", label: strings.t("effect.symphony"), cmd: ["symphony"] },
            { key: "theme",    label: strings.t("effect.theme"),    cmd: ["theme"] }
          ]
          delegate: Rectangle {
            required property var modelData
            readonly property bool isActive: root.lightsOn && root.effectKey === modelData.key
            Layout.fillWidth: true
            Layout.preferredHeight: Style.space(30)
            radius: root.chipRadius
            color: isActive ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.08)
            border.width: 1
            border.color: isActive ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.14)

            Text {
              textFormat: Text.PlainText
              anchors.centerIn: parent
              text: modelData.label
              color: isActive ? root.onAccentColor : Commons.Color.popups.text
              font.family: Style.font.family
              font.pixelSize: Style.font.bodySmall
              font.bold: isActive
            }

            MouseArea {
              anchors.fill: parent
              onClicked: root.runKira(modelData.cmd)
            }
          }
        }
      }

      // Quick multi-color effects grid
      Column {
        width: parent.width
        spacing: Style.space(5)

        Text {
          textFormat: Text.PlainText
          text: strings.t("section.effects")
          color: Qt.alpha(Commons.Color.popups.text, 0.65)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          font.bold: true
        }

        GridLayout {
          width: parent.width
          columns: 4
          columnSpacing: Style.space(5)
          rowSpacing: Style.space(5)

          Repeater {
            model: [
              { key: "aurora",    label: strings.t("effect.aurora") },
              { key: "comet",     label: strings.t("effect.comet") },
              { key: "rain",      label: strings.t("effect.rain") },
              { key: "breathing", label: strings.t("effect.breathing") },
              { key: "gradient",  label: strings.t("effect.gradient") },
              { key: "starry",    label: strings.t("effect.starry") },
              { key: "visor",     label: strings.t("effect.visor") },
              { key: "rainbow",   label: strings.t("effect.rainbow") }
            ]
            delegate: Rectangle {
              required property var modelData
              readonly property bool isActive: root.lightsOn && root.effectKey === modelData.key
              Layout.fillWidth: true
              Layout.preferredHeight: Style.space(26)
              radius: root.chipRadius
              color: isActive ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.08)

              Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: modelData.label
                color: isActive ? root.onAccentColor : Commons.Color.popups.text
                font.family: Style.font.family
                font.pixelSize: Style.font.caption
                font.bold: isActive
                elide: Text.ElideRight
                width: parent.width - Style.space(6)
                horizontalAlignment: Text.AlignHCenter
              }

              MouseArea {
                anchors.fill: parent
                onClicked: root.runKira(["effect", modelData.key, "--theme-colors"])
              }
            }
          }
        }
      }

      // Brightness quick presets
      Column {
        width: parent.width
        spacing: Style.space(5)

        RowLayout {
          width: parent.width
          Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: strings.t("section.brightness")
            color: Qt.alpha(Commons.Color.popups.text, 0.65)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            font.bold: true
          }
          Text {
            textFormat: Text.PlainText
            text: strings.t("unit.percent").arg(Commons.I18n.formatNumber(root.brightness))
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            font.bold: true
          }
        }

        RowLayout {
          width: parent.width
          spacing: Style.space(5)

          Repeater {
            model: [25, 50, 75, 100]
            delegate: Rectangle {
              required property int modelData
              readonly property bool isActive: root.brightness === modelData
              Layout.fillWidth: true
              Layout.preferredHeight: Style.space(26)
              radius: root.chipRadius
              color: isActive ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.08)

              Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: strings.t("unit.percent").arg(Commons.I18n.formatNumber(modelData))
                color: isActive ? root.onAccentColor : Commons.Color.popups.text
                font.family: Style.font.family
                font.pixelSize: Style.font.caption
                font.bold: isActive
              }

              MouseArea {
                anchors.fill: parent
                onClicked: {
                  root.brightness = modelData
                  root.runKira(["brightness", String(modelData)])
                }
              }
            }
          }
        }
      }

      // Per-component quick status & power toggles
      Column {
        width: parent.width
        spacing: Style.space(4)
        visible: root.deviceItems.length > 0

        Text {
          textFormat: Text.PlainText
          text: strings.t("section.components")
          color: Qt.alpha(Commons.Color.popups.text, 0.65)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          font.bold: true
        }

        Repeater {
          model: root.deviceItems
          delegate: Rectangle {
            required property var modelData
            width: parent.width
            height: Style.space(26)
            radius: root.chipRadius
            color: Qt.alpha(Commons.Color.popups.text, 0.05)

            RowLayout {
              anchors.fill: parent
              anchors.leftMargin: Style.space(8)
              anchors.rightMargin: Style.space(8)
              spacing: Style.space(6)

              Rectangle {
                Layout.preferredWidth: Style.space(8)
                Layout.preferredHeight: Style.space(8)
                radius: Style.space(4)
                color: modelData.devEnabled && root.lightsOn
                       ? modelData.previewColor
                       : Qt.alpha(Commons.Color.popups.text, 0.3)
              }

              Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: modelData.name
                color: Commons.Color.popups.text
                opacity: modelData.devEnabled ? 1.0 : 0.45
                font.family: Style.font.family
                font.pixelSize: Style.font.caption
                elide: Text.ElideRight
              }

              Text {
                textFormat: Text.PlainText
                text: modelData.devEnabled ? root.effectTitle(modelData.effectKey) : strings.t("effect.off")
                color: modelData.devEnabled ? Commons.Color.accent : Qt.alpha(Commons.Color.popups.text, 0.45)
                font.family: Style.font.family
                font.pixelSize: Style.font.caption
              }
            }

            MouseArea {
              anchors.fill: parent
              onClicked: root.runKira(["device", modelData.id, modelData.devEnabled ? "--disable" : "--enable"])
            }
          }
        }
      }

      // Open full Kira-RGB Studio button
      Rectangle {
        width: parent.width
        height: Style.space(32)
        radius: root.chipRadius
        color: Qt.alpha(Commons.Color.popups.text, 0.1)
        border.width: 1
        border.color: Qt.alpha(Commons.Color.popups.text, 0.18)

        Text {
          textFormat: Text.PlainText
          anchors.centerIn: parent
          text: strings.t("action.openStudio")
          color: Commons.Color.popups.text
          font.family: Style.font.family
          font.pixelSize: Style.font.bodySmall
          font.bold: true
        }

        MouseArea {
          anchors.fill: parent
          onClicked: root.openStudio()
        }
      }
    }
  }
}
