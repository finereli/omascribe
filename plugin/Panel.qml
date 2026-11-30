import QtQuick
import Quickshell
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Text.js" as T

// Omascribe in the bar: a microphone that's dim while it listens, takes the
// accent when it sees a call, and turns the urgent color while recording.
// The panel is a remote for the omascribe service (see ../src), which does
// the recording whether or not the panel is open.
Panel {
  id: root
  moduleName: "omascribe"
  ipcTarget: "omascribe"
  manageIpc: false

  Service { id: svc }
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // An empty state while the service is down, so bindings read blanks.
  readonly property var st: svc.st || ({})
  readonly property bool up: svc.up
  readonly property bool recording: up && st.state === "recording"
  readonly property bool finishing: up && st.state === "finishing"
  readonly property bool paused: recording && st.paused === true
  readonly property bool callSeen: up && st.callApp !== ""

  readonly property color foreground: bar ? bar.foreground : Commons.Color.foreground
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent
  readonly property color accent: Commons.Color.accent
  readonly property color dim: Qt.darker(foreground, 1.55)
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family

  function glyph(cp) { return String.fromCodePoint(cp) }
  readonly property string gMicIdle: glyph(0xF036E)
  readonly property string gMic: glyph(0xF036C)
  readonly property string gMicOff: glyph(0xF036D)
  // The shape says what's going on, never the color: some themes' reds and
  // accents are dimmer than their text. Outline while it listens, filled
  // while it records.
  readonly property string stateGlyph: !up ? gMicOff : paused ? gPause : recording || finishing ? gMic : gMicIdle
  readonly property string gFile: glyph(0xF0219)
  readonly property string gFolder: glyph(0xF0770)
  readonly property string gPause: glyph(0xF03E4)
  readonly property string gPlay: glyph(0xF040A)

  // The recording's clock runs here, from when it started, so the service
  // doesn't push a state every second just to move it.
  property double now: Date.now()
  Timer {
    interval: 1000
    repeat: true
    running: root.recording
    triggeredOnStart: true
    onTriggered: root.now = Date.now()
  }
  readonly property real elapsed: !up ? 0 : st.startedAt > 0 ? (now - st.startedAt) / 1000 : st.duration

  readonly property string headline: !up ? strings.t("offline")
    : paused ? strings.t("paused") + " · " + T.clock(elapsed)
    : recording ? strings.t("recording") + " · " + T.clock(elapsed)
    : finishing ? strings.t("finishing")
    : callSeen ? strings.t("callNotRecording").arg(st.callApp)
    : st.autoRecord ? strings.t("listening")
    : strings.t("autoOff")

  readonly property string problemText: {
    if (!up) return strings.t("offlineDetail")
    if (st.problemKind === "noKey") return strings.t("noKey")
    if (st.problemKind === "noCredit") return strings.t("noCredit")
    if (st.problemKind === "offline") return strings.t("offlineNet")
    if (st.problemKind === "noSuperwhisper") return strings.t("noSuperwhisper")
    if (st.problemKind === "superwhisperBusy") return strings.t("superwhisperBusy")
    if (st.problemKind === "superwhisper") return strings.t("superwhisperFailed").arg(st.problem)
    if (st.problemKind === "deadMic") return strings.t("deadMic")
    return st.problem || ""
  }

  property string copiedPath: ""
  Timer { id: copiedReset; interval: 1500; onTriggered: root.copiedPath = "" }

  // A recording that ends by itself just as you click Stop leaves the Record
  // button under the pointer, so a start right after an end is ignored.
  property double endedAt: 0
  readonly property bool busy: recording || finishing
  onBusyChanged: if (!busy) endedAt = Date.now()
  // Says which it means, start or stop, so a late click can't do the opposite.
  function toggleRecording() {
    if (!up || finishing) return
    if (recording) svc.call("stop")
    else if (Date.now() - endedAt > 2000) svc.call("start")
  }
  function togglePause() { if (recording) svc.call("togglePause") }
  function copyPath(path) {
    if (!path) return
    svc.call("transcript", { path: path }, function(r) {
      if (!r.ok || !r.data) return
      Quickshell.clipboardText = r.data
      root.copiedPath = path
      copiedReset.restart()
    })
  }
  property bool titleSaved: false
  Timer { id: titleSavedReset; interval: 1500; onTriggered: root.titleSaved = false }

  // The row the keyboard or mouse is on; -1 is none.
  readonly property var calls: svc.recent.slice(0, 5)
  property int cursor: -1
  onOpenedChanged: if (opened) cursor = -1
  onCallsChanged: if (cursor >= calls.length) cursor = -1
  function selectedPath() {
    if (busy || calls.length === 0) return ""
    return calls[Math.max(0, cursor)].path
  }
  // The service opens files: it knows which app takes Markdown.
  function openPath(path) { if (path) svc.call("open", { path: path }) }
  function setAuto(on) { svc.call("autoRecord", { on: on }) }

  ShellIpc {
    target: "omascribe"
    function open(): void { root.open() }
    function close(): void { root.close() }
    function toggle(): void { root.toggle() }
    function record(): void { root.toggleRecording() }
    function pause(): void { root.togglePause() }
  }

  // ---- bar icon ----

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.stateGlyph
    tooltipText: root.recording ? root.st.title + " · " + T.clock(root.elapsed) : root.headline
    onPressed: function(b) {
      if (b === Qt.MiddleButton) root.toggleRecording()
      else root.toggle()
    }
  }

  // ---- the panel ----

  KeyboardPanel {
    id: panel
    anchorItem: button
    owner: root
    bar: root.bar
    open: root.opened
    focusTarget: panel.loadedContent
    contentWidth: panel.fittedContentWidth(Style.space(400))
    contentHeight: panel.fittedContentHeight(panel.loadedContentHeight, Style.space(620))

    content: PanelKeyCatcher {
      id: keys
      implicitHeight: column.implicitHeight
      anchors.fill: parent
      blocked: titleField.activeFocus || keyField.activeFocus
      onCloseRequested: root.close()
      onTabRequested: function(direction) { root.switchPanel(direction) }
      // Enter asks for both return and activate, Space only for activate.
      // Enter is for the selected call; only Space records.
      property bool entered: false
      onReturnRequested: entered = true
      onActivateRequested: {
        if (entered) { entered = false; if (root.cursor >= 0) root.copyPath(root.selectedPath()) }
        else root.toggleRecording()
      }
      onMoveRequested: function(dx, dy) {
        if (dy === 0 || root.busy || root.calls.length === 0) return
        root.cursor = Math.max(0, Math.min(root.calls.length - 1, root.cursor + dy))
      }
      onTextKey: function(t) {
        if (t === "c" || t === "C") root.copyPath(root.selectedPath())
        else if (t === "o" || t === "O") root.openPath(root.selectedPath())
        else if (t === "a" || t === "A") { if (root.up) root.setAuto(!root.st.autoRecord) }
        else if (t === "p" || t === "P") root.togglePause()
      }

        Column {
          id: column
          width: parent.width
          spacing: Style.space(12)

          PanelHero {
            id: hero
            width: parent.width
            title: root.headline
            meta: root.busy && root.st.title ? root.st.title + (root.st.app && root.st.app !== root.st.title ? " · " + root.st.app : "") : ""
            foreground: root.foreground
            fontFamily: root.fontFamily
            iconOpacity: root.up ? 1 : 0.5
            iconComponent: Component {
              Text {
                textFormat: Text.PlainText
                text: root.stateGlyph
                color: root.foreground
                font.family: root.fontFamily
                font.pixelSize: Style.font.display
              }
            }
            trailingControl: Component {
              Row {
                spacing: Style.space(8)
                PauseButton {}
                RecordButton {}
              }
            }
          }

          Text {
            textFormat: Text.PlainText
            visible: root.problemText !== ""
            width: parent.width
            text: root.problemText
            color: root.up && root.st.problemKind !== "offline" && root.st.problemKind !== "superwhisperBusy" ? root.urgent : root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.bodySmall
            wrapMode: Text.WordWrap
          }

          // Both sides as a wave scrolling left: you above the line, them
          // below. Text would trail the speech by seconds; this is live.
          Wave {
            visible: root.recording
            width: parent.width
            height: Style.space(84)
          }

          // ---- the call being recorded ----

          TextField {
            id: titleField
            visible: root.recording
            width: parent.width
            foreground: root.foreground
            accent: root.accent
            font.family: root.fontFamily
            font.pixelSize: Style.font.body
            font.weight: Font.DemiBold
            // States arrive ten times a second, and one mustn't undo typing.
            Binding on text { when: !titleField.activeFocus; value: root.st.title || ""; restoreMode: Binding.RestoreNone }
            function save() {
              var t = text.trim()
              if (root.recording && t !== "" && t !== root.st.title) {
                svc.call("rename", { title: t })
                root.titleSaved = true
                titleSavedReset.restart()
              }
            }
            onEditingFinished: save()
            // Taken here, or the panel behind would see the key too.
            Keys.onReturnPressed: function(event) { event.accepted = true; keys.forceActiveFocus() }
            Keys.onEnterPressed: function(event) { event.accepted = true; keys.forceActiveFocus() }
            Keys.onEscapePressed: function(event) { event.accepted = true; text = root.st.title; keys.forceActiveFocus() }
          }
          Text {
            visible: titleField.visible && root.titleSaved
            textFormat: Text.PlainText
            text: strings.t("saved")
            color: root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.caption
          }

          // ---- recent calls, while nothing records ----

          PanelSeparator { visible: root.up && !root.busy; foreground: root.foreground }

          Column {
            visible: root.up && !root.busy
            width: parent.width
            spacing: Style.space(4)

            PanelSectionHeader { text: strings.t("recent"); foreground: root.foreground; fontFamily: root.fontFamily }

            Text {
              visible: root.calls.length === 0
              textFormat: Text.PlainText
              text: strings.t("noCalls")
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.bodySmall
            }

            Repeater {
              model: root.calls
              CursorSurface {
                id: callRow
                required property var modelData
                required property int index
                readonly property bool copied: root.copiedPath === modelData.path
                width: parent.width
                implicitHeight: callTitle.implicitHeight + Style.spacing.rowPaddingX
                foreground: root.foreground
                hasCursor: root.cursor === index
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  hoverEnabled: true
                  onEntered: root.cursor = callRow.index
                  onClicked: root.copyPath(callRow.modelData.path)
                }
                Text {
                  id: callTitle
                  anchors.left: parent.left
                  anchors.right: whenText.left
                  anchors.leftMargin: Style.space(10)
                  anchors.rightMargin: Style.space(8)
                  anchors.verticalCenter: parent.verticalCenter
                  textFormat: Text.PlainText
                  text: callRow.modelData.title
                  elide: Text.ElideRight
                  color: root.foreground
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.body
                }
                Text {
                  id: whenText
                  anchors.right: openIcon.left
                  anchors.rightMargin: Style.space(4)
                  anchors.verticalCenter: parent.verticalCenter
                  textFormat: Text.PlainText
                  text: callRow.copied ? strings.t("copied")
                    : callRow.modelData.at ? new Date(callRow.modelData.at).toLocaleString(Qt.locale(Commons.I18n.formatLocale), "ddd d MMM, HH:mm") : ""
                  color: callRow.copied ? root.foreground : root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                }
                // Always takes its room, so the date doesn't move on hover.
                Item {
                  id: openIcon
                  anchors.right: parent.right
                  anchors.top: parent.top
                  anchors.bottom: parent.bottom
                  width: Style.space(28)
                  opacity: callRow.hasCursor ? 1 : 0
                  Text {
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: root.gFile
                    color: openMouse.containsMouse ? root.foreground : root.dim
                    font.family: root.fontFamily
                    font.pixelSize: Style.font.body
                  }
                  MouseArea {
                    id: openMouse
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    hoverEnabled: true
                    onEntered: root.cursor = callRow.index
                    onClicked: root.openPath(callRow.modelData.path)
                  }
                  PanelToolTip { visible: openMouse.containsMouse; text: strings.t("openFile"); fontFamily: root.fontFamily }
                }
              }
            }

            LinkRow { glyphText: root.gFolder; label: strings.t("openFolder"); onClicked: root.openPath(root.st.outDir) }
          }

          // ---- settings ----

          PanelSeparator { visible: root.up; foreground: root.foreground }

          Column {
            visible: root.up
            width: parent.width
            spacing: Style.space(8)

            Item {
              width: parent.width
              implicitHeight: Math.max(autoLabel.implicitHeight, autoSwitch.implicitHeight)
              Column {
                id: autoLabel
                anchors.left: parent.left
                anchors.right: autoSwitch.left
                anchors.rightMargin: Style.space(12)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Style.space(2)
                Text {
                  width: parent.width
                  textFormat: Text.PlainText
                  text: strings.t("autoRecord")
                  color: root.foreground
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.body
                }
                Text {
                  width: parent.width
                  textFormat: Text.PlainText
                  text: strings.t("autoRecordDetail")
                  color: root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                  wrapMode: Text.WordWrap
                }
              }
              ToggleSwitch {
                id: autoSwitch
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                checked: root.up && root.st.autoRecord
                foreground: root.foreground
                onToggled: root.setAuto(!root.st.autoRecord)
              }
            }

            // Shown only when there's a choice to make.
            Text {
              visible: enginePick.visible
              textFormat: Text.PlainText
              text: strings.t("engine")
              color: root.foreground
              font.family: root.fontFamily
              font.pixelSize: Style.font.body
            }
            ButtonGroup {
              id: enginePick
              visible: root.up && root.st.hasSuperwhisper === true
              focusable: false
              foreground: root.foreground
              accent: root.accent
              fontFamily: root.fontFamily
              fontSize: Style.font.bodySmall
              options: [{ value: "superwhisper", label: "Superwhisper" }, { value: "openai", label: "OpenAI" }]
              value: root.up ? root.st.engine || "" : ""
              onChanged: function(v) { svc.call("engine", { name: v }) }
            }
            Text {
              visible: enginePick.visible
              width: parent.width
              textFormat: Text.PlainText
              text: root.st.engine === "superwhisper" ? strings.t("superwhisperDetail") : strings.t("openaiDetail")
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
              wrapMode: Text.WordWrap
            }

            // The key is asked for only until there is one.
            TextField {
              id: keyField
              visible: root.up && root.st.hasKey === false && root.st.engine === "openai"
              width: parent.width
              placeholderText: strings.t("key")
              echoMode: TextInput.Password
              foreground: root.foreground
              accent: root.accent
              font.family: root.fontFamily
              font.pixelSize: Style.font.body
              onAccepted: { svc.call("key", { key: text.trim() }); text = ""; keys.forceActiveFocus() }
            }
            Text {
              visible: keyField.visible
              width: parent.width
              textFormat: Text.PlainText
              text: strings.t("keyDetail")
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
              wrapMode: Text.WordWrap
            }
          }
        }
      }
    }

  // ---- pieces ----

  // The red button: a dot to record, a square to stop.
  component RecordButton: Item {
    implicitWidth: Style.space(40)
    implicitHeight: Style.space(40)
    visible: root.up
    Rectangle {
      anchors.fill: parent
      radius: width / 2
      color: root.recording ? root.urgent : "transparent"
      border.width: Math.max(1, Style.space(2))
      border.color: root.urgent
      opacity: root.finishing ? 0.4 : (recordMouse.containsMouse ? 0.85 : 1)
      Rectangle {
        anchors.centerIn: parent
        width: root.recording ? parent.width * 0.32 : parent.width * 0.46
        height: width
        radius: root.recording ? Math.min(Style.space(3), Style.cornerRadius) : width / 2
        color: root.recording ? root.foreground : root.urgent
      }
    }
    MouseArea {
      id: recordMouse
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: root.toggleRecording()
    }
    PanelToolTip {
      visible: recordMouse.containsMouse
      text: root.recording ? strings.t("stop") : strings.t("record")
      fontFamily: root.fontFamily
    }
  }

  // Pause without ending: shown only while recording.
  component PauseButton: Item {
    implicitWidth: Style.space(40)
    implicitHeight: Style.space(40)
    visible: root.recording
    Rectangle {
      anchors.fill: parent
      radius: width / 2
      color: root.paused ? root.accent : "transparent"
      border.width: Math.max(1, Style.space(2))
      border.color: root.paused ? root.accent : root.dim
      opacity: pauseMouse.containsMouse ? 0.85 : 1
      Text {
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: root.paused ? root.gPlay : root.gPause
        color: root.paused ? Commons.Color.background : root.foreground
        font.family: root.fontFamily
        font.pixelSize: Style.font.title
      }
    }
    MouseArea {
      id: pauseMouse
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: root.togglePause()
    }
    PanelToolTip {
      visible: pauseMouse.containsMouse
      text: root.paused ? strings.t("resume") : strings.t("pause")
      fontFamily: root.fontFamily
    }
  }

  component Wave: Item {
    id: wave
    readonly property int count: 80
    property var me: []
    property var them: []
    // Each new sample slides in over 100 ms instead of jumping a step.
    property real shift: 0
    NumberAnimation on shift { id: slide; from: 1; to: 0; duration: 100; running: false }

    Timer {
      interval: 100
      repeat: true
      running: root.recording && wave.visible
      onTriggered: {
        var m = root.paused ? 0 : (root.st.levelMe || 0), t = root.paused ? 0 : (root.st.levelThem || 0)
        wave.me = wave.me.concat([m]).slice(-wave.count - 1)
        wave.them = wave.them.concat([t]).slice(-wave.count - 1)
        slide.restart()
      }
    }
    onShiftChanged: canvas.requestPaint()
    onVisibleChanged: if (!visible) { me = []; them = [] }

    Canvas {
      id: canvas
      anchors.fill: parent
      opacity: root.paused ? 0.35 : 1
      onPaint: {
        var ctx = getContext("2d")
        ctx.reset()
        var mid = height / 2, step = width / wave.count, bar = Math.max(2, step * 0.55)
        ctx.fillStyle = Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.18)
        ctx.fillRect(0, mid - 0.5, width, 1)
        function draw(values, color, up) {
          ctx.fillStyle = color
          var n = values.length
          for (var i = 0; i < n; i++) {
            var x = width - (n - i - 1 + (1 - wave.shift)) * step - bar
            if (x < -bar) continue
            // Levels are 0..1 over 60 dB; squaring keeps room noise flat.
            var h = Math.max(1, Math.pow(values[i], 2) * (mid - 2))
            ctx.fillRect(x, up ? mid - h - 1 : mid + 1, bar, h)
          }
        }
        draw(wave.me, root.accent, true)
        draw(wave.them, Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.75), false)
      }
    }
    Text {
      anchors.left: parent.left; anchors.top: parent.top
      textFormat: Text.PlainText; text: strings.t("me")
      color: root.accent; font.family: root.fontFamily; font.pixelSize: Style.font.caption
    }
    Text {
      anchors.left: parent.left; anchors.bottom: parent.bottom
      textFormat: Text.PlainText; text: strings.t("them")
      color: root.dim; font.family: root.fontFamily; font.pixelSize: Style.font.caption
    }
  }

  component LinkRow: CursorSurface {
    property string glyphText
    property string label
    signal clicked()
    implicitWidth: linkRow.implicitWidth + Style.space(16)
    implicitHeight: linkRow.implicitHeight + Style.space(10)
    foreground: root.foreground
    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onContainsMouseChanged: parent.hasCursor = containsMouse
      onClicked: parent.clicked()
    }
    Row {
      id: linkRow
      anchors.centerIn: parent
      spacing: Style.space(6)
      Text {
        textFormat: Text.PlainText
        text: glyphText
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
        anchors.verticalCenter: parent.verticalCenter
      }
      Text {
        textFormat: Text.PlainText
        text: label
        color: root.foreground
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
        anchors.verticalCenter: parent.verticalCenter
      }
    }
  }
}
