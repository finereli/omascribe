# Omascribe

Omascribe is a simple call recorder/transcriber in the [Omarchy](https://omarchy.org) bar.

Turn on "Record automatically" and it starts transcribing as soon as you start a call (Google Meet, WhatsApp, Zoom, Slack or anything else that uses your microphone and speaker at the same time), and stops when the call ends. It's free and open source and there's no bot joining the call (I hated that we needed to do this for a few years!)

At the end of the call, the transcript and the audio get saved in `~/Downloads/Omascribe/`.

![The Omascribe panel: recent calls on the left, a call being recorded on the right](docs/panel.png)

## Why I made this

I spend a lot of my day on calls with clients, and I don't like taking notes. I'd rather listen.

It began with a sales call. A few minutes in I realized we were on *their* Google Meet, so my notetaker bot was sitting in the waiting room, and to get a transcript I'd have had to ask the buyer, mid-pitch, to let my bot in. I didn't ask. Afterwards I tried to write down what they'd told me, and I'd missed things that turned out to be important. So I built [Scribe](https://github.com/finereli/scribe) for the Mac, and it has been how I keep track of calls since.

Then I moved to Omarchy (awesome!) and needed something that would work here.

It's dead simple - no summaries, no task lists, nothing except the recording and the transcript. Claude Code can access the transcripts on disk and I occasionally copy/paste them to send them to the people I talked to. We all have agents now.

## What you get

- **Any app.** A call is any app that has the microphone open while it plays sound. With automatic recording on, nobody has to click anything. It's off until you turn it on.
- **Who said what.** Your microphone is "Me" and what comes out of your speakers is "Them".
- **A file per call.** Markdown, with the audio next to it as a stereo `.ogg`: you on the left, them on the right, about 14 MB an hour.
- **A choice of transcription.** With Superwhisper there's no key to get, and its offline modes keep the speech on your machine. With OpenAI you use your own key, for about 30 cents an hour, and can switch languages mid-call.
- **Voice notes.** With no call going, press record and talk. You can pause.
- **Crashes are survivable.** Each turn is saved as it arrives, and a call cut short is written up at the next start.

## Next to the alternatives

I looked these up in November and December 2026. They change a lot, so make sure to check.

| | Omascribe | [Meeting Recorder](https://github.com/jankeesvw/omarchy-meeting-recorder) | [Anarlog](https://github.com/fastrepl/anarlog) (was Hyprnote) | [Meetily](https://github.com/Zackriya-Solutions/meetily) | [Granola](https://www.granola.ai) | [Fathom](https://www.fathom.ai) |
|---|---|---|---|---|---|---|
| On Linux | Arch package, x86_64 and ARM | Arch package, x86_64 | AppImage and .deb, x86_64 and ARM | AppImage and .deb, x86_64 | No official app | No desktop app, so a bot joins the call. Recording without one is still rolling out |
| Where you use it | The Omarchy bar, or a terminal | An app, with a bar widget | An app with a notes editor | An app | An app with a notes editor | A web app |
| Transcription | Superwhisper, or OpenAI with your key, during the call | Whisper on your machine, after the call | A provider you choose; on-device models on some Macs | Whisper or Parakeet on your machine | Their cloud | Their cloud |
| Your transcripts | Markdown files | Markdown files, with a player | A local SQLite database, with Markdown export | Stored by the app on your machine | Their cloud | Their cloud |
| Summaries | None; use your own AI | Chapters, by your own agent | Built in, with your own AI or theirs | Built in, local or cloud | Built in | Built in |
| Price | Free. With OpenAI, about 30 cents an hour | Free | Free, with paid hosting | Free, with a paid Pro | Free tier, paid plans | Free plan, paid from $15 a month |

On Omarchy, [Meeting Recorder](https://github.com/jankeesvw/omarchy-meeting-recorder) is the closest to this. It has a lot more in it: a player, names for speakers, editing, imports, video, and everything stays on your machine. If that's what you want, use it. Omascribe is smaller: it notices the call, writes it down as you talk, and runs on ARM too.

If you want notes written for you in a full app, Anarlog is the one I'd look at on Linux. If no audio may leave your machine and you want summaries too, look at Meetily. Omascribe is for people who already have an AI agent they like and just want a good transcript to give it.

## Good to know

- Nobody on the call is told you're recording. Whether you need to ask depends on where you and they are, and that's up to you.
- With OpenAI, what's said goes to OpenAI. With Superwhisper in Cloud mode, it goes to Superwhisper's cloud.
- With Superwhisper, every turn is also added to its dictation history.
- Everything your speakers play during a call is "Them", including a video in another tab. On a group call, so is everyone else.
- The panel is in English only so far.
- I run it on ARM (a MacBook Air with Asahi). The package allows x86_64, and it's built and tested there on every push, but nobody has used it on a call there yet.

## Install

```sh
git clone https://github.com/finereli/omascribe && cd omascribe
bin/install                                   # builds and installs the package
omascribe setup                               # puts it in the bar, and starts it now and at login
```

To record calls by itself, turn on "Record automatically" in the panel, or run `omascribe auto on`.

If you have Superwhisper, that's all. Otherwise paste an [OpenAI key](https://platform.openai.com/api-keys) into the panel, or run `omascribe key sk-...`.

## Remove

```sh
systemctl --user disable --now omascribe
omarchy plugin disable omascribe
rm ~/.config/omarchy/plugins/omascribe        # the link setup made
sudo pacman -R omascribe
```

Your calls stay in `~/Downloads/Omascribe/`. The key and settings are in `~/.config/omascribe/`.

## Use

Click the microphone in the bar. Middle-click it to record or stop without opening the panel.

| Key | What you do with it |
| --- | --- |
| Space | Record or stop |
| P | Pause or resume |
| Up, Down | Select a recent call |
| Enter or C | Copy its transcript |
| O | Open its transcript |
| A | Turn automatic recording on or off |
| Tab | Go to the next panel |
| Esc | Close |

Clicking a recent call also copies it. A call can be renamed in the panel while it's recording.

---

# For agents

The rest is reference, for coding agents and for people working on Omascribe.

## Reading calls

Transcripts are `~/Downloads/Omascribe/YYYY-MM-DD HHMM Title.md`, in local time. Audio has the same name with `.ogg`. A second file with the same name gets ` (2)`. The Scribe browser extension writes the same format, to `~/Downloads/Scribe/`.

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

- `app` is missing for voice notes. `missing_turns` is there when some turns couldn't be transcribed; the audio has them. `with` and `people` come only from the extension.
- When only you spoke, the body is one plain paragraph with no speaker labels.
- A note under 30 seconds with nothing said isn't saved.
- Times are from the start of the recording, pauses included.

## Commands

| Command | |
| --- | --- |
| `omascribe setup` | Start the service now and at login, and put the widget in the bar. Safe to run again |
| `omascribe status [--json]` | What it's doing, and the last file |
| `omascribe start`, `stop`, `toggle` | Record, or stop. Prefer `start` and `stop` in scripts: they can't do the opposite of what you meant |
| `omascribe pause`, `resume` | Pause without ending the recording |
| `omascribe rename <title>` | Rename the current or last call. The file name stays |
| `omascribe auto on\|off` | Record calls automatically. Off until you turn it on |
| `omascribe engine openai\|superwhisper\|auto` | `auto` is OpenAI if there's a key, else Superwhisper if it's installed |
| `omascribe key <key>` | Save an OpenAI key. `OPENAI_API_KEY` is used if there's none |
| `omascribe transcript` | Print the current or last call |
| `omascribe open <path>` | Open a transcript or folder |

Exit code 0 or 1, with errors on stderr. Panel: `omarchy-shell omascribe open|close|toggle|record|pause`.

Don't restart the service while `omascribe status` says it's recording. The call is saved, but ends up in two files.

## Socket

`$XDG_RUNTIME_DIR/omascribe.sock`, one JSON object per line. You send `{"id": 1, "cmd": "status", "args": {}}` and get `{"id": 1, "ok": true, "data": ...}` or `{"id": 1, "ok": false, "error": "..."}`. A `{"event": "state", "data": {...}}` line comes on connecting and on every change, ten times a second while recording.

State includes `state` (`idle`, `recording`, `finishing`), `paused`, `title`, `app`, `callApp`, `startedAt`, `levelMe`, `levelThem`, `engine`, `hasKey`, `hasSuperwhisper`, `autoRecord`, `problem`, `problemKind`, `lastFile`, `outDir`, `transcript` (the last few turns) and `recent`. `transcript` with `{"path": ...}` returns a finished call's file, for `.md` files directly in `outDir` only.

## Files

| Path | |
| --- | --- |
| `~/Downloads/Omascribe/` | Transcripts and audio |
| `~/.local/share/omascribe/calls/<id>/` | Each call's working copy: `session.json`, saved after every turn, and each side's audio until it's merged |
| `~/.config/omascribe/settings.json` | Key, engine and auto-record. Mode 0600. Don't print it |
| `~/.config/omarchy/plugins/omascribe` | Link to the bar plugin |
| `journalctl --user -u omascribe` | Log |

## How it works

`omascribe serve` is a Qt service run by systemd, and has all the logic. `plugin/` is a Quickshell bar widget, a remote for it over the socket; recording goes on with the panel closed.

| Source | |
| --- | --- |
| `src/callwatcher` | Polls `pactl` once a second. A call is one app with both a microphone stream and a playing stream, for 3 seconds, that has made a second of sound. It's over when the streams are gone for 4. The sound is measured per stream with `pw-record` and not kept, and only until the call begins. A browser is one app, so dictating in one tab with music in another looks like a call |
| `src/callinfo` | Names a call from its window title, through `hyprctl`. Meet only; others are named after the app |
| `src/audiosource` | `pw-record` for the mic and the default sink's monitor. Both follow the default devices |
| `src/echocanceller` | WebRTC echo cancellation on the mic |
| `src/turns` | Cuts each side into turns at pauses |
| `src/transcriber` | OpenAI, up to 6 turns at once, no language set; or Superwhisper, one at a time, through `superwhisper transcribe` and `read`. Both retry |
| `src/transcript` | Turns, Markdown, and the filter for your turns that mostly repeat theirs (echo the canceller missed) |
| `src/recorder` | One recording: audio, turns, working copy |
| `src/library` | Finished files, and recovery of calls cut short |
| `src/backend`, `src/control`, `src/main` | State and commands, the socket, the CLI |

A microphone that sends exact digital silence for ten seconds is broken, and is reported as `deadMic`.

## Develop

```sh
bin/build    # build/omascribe
bin/test     # unit tests, offscreen
bin/install  # package and install; then: systemctl --user restart omascribe
```

To work on the panel, link `plugin/` from your clone into `~/.config/omarchy/plugins/omascribe`, and run `omarchy restart shell` after a change if it isn't picked up. It needs Qt 6, PipeWire, `pactl`, `ffmpeg`, `libnotify` and `webrtc-audio-processing-1`. Visible text is in `plugin/i18n/en.json`.

MIT licensed.
