import QtQuick
import Quickshell
import Quickshell.Io

// The panel's line to the omascribe service: JSON lines over a unix socket.
//
// systemd runs the service; the panel never starts it. While it's down the
// panel says so and keeps trying to connect.
Item {
  id: svc

  readonly property string socketPath: (Quickshell.env("XDG_RUNTIME_DIR") || "/tmp") + "/omascribe.sock"
  // The service's latest state, or null while it isn't running.
  property var st: null
  readonly property bool up: sock.connected && st !== null
  // The lists, kept apart from st and replaced only when they change.
  // Reassigning a list rebuilds every row drawn from it, and while recording
  // the state arrives ten times a second: a row rebuilt under the pointer
  // loses the click.
  property var transcript: []
  property var recent: []

  property int _seq: 0
  property var _pending: ({})

  Socket {
    id: sock
    path: svc.socketPath
    parser: SplitParser {
      onRead: function(line) { svc._handle(line) }
    }
    onConnectedChanged: {
      if (connected) return
      svc.st = null
      var pending = svc._pending
      svc._pending = {}
      for (var id in pending) pending[id]({ ok: false, error: "Omascribe stopped" })
    }
  }

  // Connecting to a socket nobody listens on fails quietly, so keep trying.
  Timer {
    interval: 2000
    repeat: true
    running: !sock.connected
    triggeredOnStart: true
    onTriggered: {
      sock.connected = false
      sock.connected = true
    }
  }

  function call(cmd, args, cb) {
    if (!sock.connected) { if (cb) cb({ ok: false, error: "Omascribe isn't running" }); return }
    var id = ++_seq
    if (cb) _pending[id] = cb
    sock.write(JSON.stringify({ id: id, cmd: cmd, args: args || {} }) + "\n")
    sock.flush()
  }

  function _handle(line) {
    var msg
    try { msg = JSON.parse(line) } catch (e) { return }
    if (msg.event === "state") {
      var d = msg.data
      if (JSON.stringify(d.transcript) !== JSON.stringify(transcript)) transcript = d.transcript || []
      if (JSON.stringify(d.recent) !== JSON.stringify(recent)) recent = d.recent || []
      st = d
      return
    }
    var cb = _pending[msg.id]
    if (cb) {
      delete _pending[msg.id]
      cb(msg)
    }
  }
}
