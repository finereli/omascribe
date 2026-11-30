# Omascribe

Omascribe records your calls and writes them down, from the Omarchy bar. It notices a call by itself, in any app: Google Meet in a tab or in Chromium's side panel, WhatsApp, Zoom, Slack. When the call ends, the transcript is a Markdown file in `~/Downloads/Scribe/`, where Claude Code or any other agent can read it.

No bot joins the call. Omascribe listens to your microphone and to what your speakers play, through PipeWire, and transcribes each turn with Superwhisper or with OpenAI and your own key.

It's two pieces: `omascribe serve`, a service systemd runs, which does all the work; and a bar plugin, which shows what it's doing and drives it. The bar icon is an outlined microphone while it listens, a filled one while it records, a pause sign while paused, and crossed out when the service is down. Its panel has the recording with a live wave of both sides, recent calls and auto-record.

## How it works

- **Noticing a call.** A call is an app that has the microphone open while it plays sound. Omascribe asks PipeWire once a second. Dictation and voice notes use the mic without playing anything, so they don't count. A call counts after three seconds and ends four seconds after it's gone.
- **Both sides.** The mic is you; the default speakers' audio is them. Both follow the default devices, so switching to headphones mid-call keeps working.
- **Echo.** On laptop speakers the mic hears the call too. Omascribe runs WebRTC's echo canceller (the one Chrome uses) on the mic, and drops any of your turns whose words mostly repeat what they just said.
- **Turns.** Each speaker's audio is cut into turns at pauses, and each turn is transcribed by itself, a second or two after someone stops talking.
- **Transcribing.** Superwhisper needs no key: Omascribe hands it one turn at a time and uses its mode and language, so its offline modes keep the call on your machine. Every turn is added to Superwhisper's history. OpenAI needs a key, and no language is set, so calls that switch between languages work. Until you choose, Omascribe uses your key if there is one, and Superwhisper otherwise.
- **Nothing is lost.** The call is saved as it happens in `~/.local/share/omascribe/calls/<id>/`: `session.json` after every turn, and each side's audio as Opus. When it ends, the audio is saved beside the transcript as a stereo `.ogg`, you on the left and them on the right, about 14 MB an hour. If Omascribe dies mid-call, the next start writes the transcript from what it had.

The transcript format is the same as the Scribe browser extension's, so both land in one folder:

```
---
title: "Weekly with Dana"
date: 2026-11-12T16:30:00+01:00
duration: "42:10"
app: "Google Meet"
scribe_id: 6f1c...
---

# Weekly with Dana

**Me** [0:00]: ...

**Them** [0:14]: ...
```

A Meet call takes its title from the tab. Anything else is named after the app, and you can rename it in the panel while it records.

A microphone that sends pure digital silence is broken, not quiet, and the panel says so.

## Install

```sh
bin/install                                   # builds and installs the package
systemctl --user enable --now omascribe       # starts it now and at login
ln -s /usr/share/omascribe/plugin ~/.config/omarchy/plugins/omascribe
omarchy bar put omascribe
omascribe key sk-...                          # only for OpenAI; or paste it in the panel
```

It needs PipeWire (`pw-record`, `pactl`), `ffmpeg`, `webrtc-audio-processing-1` and Qt 6, all part of Omarchy.

## Use

Click the microphone in the bar. In the panel:

| Key | Does |
| --- | --- |
| Space | Record or stop (with no call going, it records a note) |
| P | Pause or resume |
| Up, Down | Select a recent call |
| Enter or C | Copy its transcript |
| O | Open its transcript |
| A | Turn auto-record on or off |
| Tab | Next panel |
| Esc | Close |

Clicking a recent call copies its transcript. Middle-clicking the icon records or stops without opening the panel.

From a terminal or an agent:

```sh
omascribe status [--json]
omascribe toggle | start | stop | pause | resume
omascribe rename "Weekly with Dana"
omascribe auto on|off
omascribe engine openai|superwhisper|auto
omascribe transcript
```

The service's socket is `$XDG_RUNTIME_DIR/omascribe.sock`: one JSON object per line, `{"id": 1, "cmd": "status", "args": {}}` in, a reply with the same `id` out, and `{"event": "state", "data": {...}}` whenever anything changes.

## Develop

```sh
bin/build    # build/omascribe
bin/test     # unit tests, offscreen
```

## Known gaps

- Everything the speakers play during a call is "them", so a video playing in another tab ends up in the transcript.
- On group calls every remote voice is "Them".
- A note under 30 seconds with nothing said isn't saved.
- The panel is English only so far; translations go in `plugin/i18n/`.
