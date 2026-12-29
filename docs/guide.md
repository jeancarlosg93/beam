# Beam guide

Everything Beam does, in detail. The [README](../README.md) has the short version and the installation.

- [Running a screening](#running-a-screening)
- [Preview, blackout and presentation](#preview-blackout-and-presentation)
- [Playlists](#playlists)
- [Displays](#displays)
- [Chromecast](#chromecast)
- [Fire TV and DLNA TVs](#fire-tv-and-dlna-tvs)
- [Media controls and shortcuts](#media-controls-and-shortcuts)
- [Command line](#command-line)
- [Files, language and environment](#files-language-and-environment)
- [Translations](#translations)
- [Building, testing and packaging](#building-testing-and-packaging)

## Running a screening

1. Add local videos with **Add media**, drag and drop, or `beam file.mp4`.
2. Choose the output connector and **Start projection**. It opens standby; choose a standby image in Settings if desired.
3. Click a row to prepare its cue, scrub the private cue position or enter a start time in seconds. **Play cue** switches the audience output. A row's play icon also starts that row explicitly.
4. **Pause** holds the frame, **Stop** returns to standby, and **End projection** closes the output. EOF returns to standby unless **Auto next** is enabled. Repeat wraps the queue. Next, Previous and Auto next pass over missing files; Auto next also passes over files that turn out to be unplayable, and says so.

Beam runs once per session: starting it again, or opening a file with it, brings the running window forward and adds the file there.

Selecting or editing a cue never redirects live transport or MPRIS. Queue entries have independent IDs, even for duplicate paths; drag a row anywhere to reorder it (the others make room, Escape cancels), or use its move arrows. Rows, monitors, media keys and Chromecast show the title stored in the file, falling back to the file name. Missing files can be relinked in Settings.

## Preview, blackout and presentation

**Preview** plays both monitors in real time, at the media's own frame rate. **Cue** shows the prepared video at its start point; its play button rolls the cue privately, without sound, and never touches the audience. **Output** follows the audience player's clock: it plays the same item with the same position, speed, subtitles and aspect, and is pulled back if it drifts. Each monitor is a separate silent libmpv player inside the controller, so previewing does not take frames from the projection. Output is therefore a synchronized copy rather than a capture of the display; check the display itself for cabling or picture-setting problems. The last picture stays up until the next one is decoded; a file that cannot be shown says so. Preview is on at launch; switching it off stops both players.

**Blackout** (`B`) masks the audience picture, including subtitles, while preserving playback position and playing/paused intent. Settings chooses whether audio continues. Master mute/volume changes made during blackout remain in effect afterward. Blackout stays engaged through Stop, EOF, Next and new cues until explicitly cleared; End projection clears it.

Settings lists audio devices by their mpv identity, with **System default** and an explicit unavailable state for a disconnected saved device. Select a device to apply it and save the choice. A missing saved device uses the system default until it returns or you choose another device.

Cue settings include embedded audio and subtitle tracks, subtitles off, original aspect (default), fill/crop, or explicit 4:3 / 16:9 aspect. Reset restores defaults. These settings take effect on the next explicit play of that item, even if the same entry is currently live. Missing embedded tracks fall back to automatic audio / subtitles off.

Per-item volume is an absolute 0–100 override; **Inherit master volume** is the default. The master slider and MPRIS Volume always control the saved master level. An item override takes precedence until that item ends; master mute always applies to every item. The override never changes the master value or leaks into the next item's inherited volume.

## Playlists

**Save** writes a named `.beam` JSON playlist (format `beam-playlist`, version 2) atomically. It stores order, stable IDs, absolute local paths, cue positions, track selections, aspect and item volume. The current playlist is also saved to the session after every change, so quitting never asks: the same videos are there next time. Opening another playlist requires saving or explicitly discarding unsaved edits.

Open/import local `.m3u` or `.m3u8` playlists with UTF-8 paths; relative paths resolve against that playlist's directory. Settings exports relative UTF-8 M3U8. Order and duplicate paths survive exchange. M3U cannot carry Beam IDs, start positions, aspect, tracks or volume, so those settings reset on import. Names with colons and `file://` addresses are fine; remote URLs are rejected. Opening or dropping one playlist file opens it as the playlist, and asks first when there are unsaved edits.

Durations, titles and tracks are read a few files at a time in the background and remembered beside the session, so a file is only inspected again when it changes; totals distinguish known duration from unknown items.

## Displays

Output is selected by stable connector name with readable monitor details. **Identify displays** shows temporary numbered overlays (five seconds; Escape or click dismisses). Start projection, then invoke **Test pattern** in Settings to check framing, aspect and colors; **Return to standby** ends testing. Test pattern refuses to replace live playback. Disconnecting the selected output closes projection and preserves its identity; reconnect and explicitly restart, or choose another display. Beam never silently moves live output to a different connector.

For Beam-only no-dimming and keep-awake rules on current Omarchy/Hyprland Lua:

```sh
bin/install --setup-output
```

This opt-in action backs up `~/.config/hypr/looknfeel.lua`, preserves unrelated settings, adds only the `^beam-output$` rule, and checks `hyprctl reload` / `configerrors`. Validation failure rolls back. Repeating it is safe. Ordinary installation does not change desktop configuration. Projection itself keeps the desktop awake, including during pause and standby, until it is ended; the rule additionally prevents dimming. Current rule syntax: [Hyprland window rules](https://wiki.hypr.land/configuring/core/rules/window-rules/).

The audience process has a private IPC socket, `--no-config`, no controls/OSD or keyboard bindings. Personal mpv scripts cannot affect the clean output. Original media are never modified. Video is decoded on the GPU where mpv considers that safe; `BEAM_HWDEC=no` (or another mpv `hwdec` value) overrides it for a driver that misbehaves.

If the audience process crashes during a screening, Beam opens it again at the same position, paused or blacked out as it was, and shows what happened. A second crash right after that leaves projection closed. If it stops responding, Beam says so; **End projection** always closes it. The audience process never outlives Beam.

## Chromecast

Choose **Wireless · Chromecast** in the output selector; Beam searches for
receivers right away (and again at startup when it reopens in wireless mode), and
**Search** looks again. Select a receiver, then **Connect**. The receiver and computer must share a reachable local
network. **Play cue** sends only that video and its start position; choosing or
editing the next cue stays private. Play/pause, seek, stop, master mute/volume,
item volume, Auto next and Repeat use the receiver. Output type and receiver UUID
are saved, but Beam never reconnects or resumes automatically at startup.

Chromecast needs PyChromecast 14.x for Python 3.11+; ordinary local projection
needs no Python package. On Arch, install the optional dependency:

```sh
sudo pacman -S python-pychromecast
```

Elsewhere, `bin/setup-chromecast` from the source checkout creates
`~/.local/share/beam/cast-env` with it, which Beam prefers when it exists. `BEAM_CAST_PYTHON=/absolute/path/to/python` selects
another interpreter. The helper is embedded in the Beam executable, so user and
Arch installations do not need a separate helper file.

Discovery uses mDNS (UDP 5353). When a video is explicitly played, Beam opens an
HTTP server on an on-link LAN interface when available, on TCP port 45000
(`BEAM_CAST_PORT` selects another port). Local HTTP replies bypass overlapping VPN
routes without changing system routing. The firewall must permit the receiver to reach that port; Omarchy's does
not until you open it:

```sh
sudo ufw allow 45000/tcp comment 'Beam Chromecast'
```

Beam listens there only while connected to a receiver. To let in nothing but the
receiver, name its address, which then has to stay the same:
`sudo ufw allow proto tcp from 192.168.1.30 to any port 45000`. If the receiver
never comes for a video, Beam says so and shows the command. Guest Wi-Fi/client
isolation can prevent it too. Only the current video is accessible through a random
URL; no directory or private cue is published. Stop, switching videos and
Disconnect revoke the URL. Active responses already being read may finish.

MP4 files with H.264 (8-bit 4:2:0, up to
1080p) and AAC/MP3 audio, and WebM with VP8 and Opus/Vorbis, are sent unchanged.
Anything else is marked **Needs preparing for the receiver** in the playlist.
**Prepare** on that row (or **Prepare all** in the playlist header) makes a
Chromecast-ready MP4 copy ahead of the screening, one file at a time; **Cancel**
on a queued or converting row stops it. Closing Beam ends projection but not
preparation: it keeps running without a window until the queued copies are
written, then exits; opening Beam or a file meanwhile brings that window back.
Until then media keys cannot start playback, and a copy that fails is reported
in a desktop notification. If Beam is
stopped anyway, unfinished items are queued again the next time it starts with
wireless output selected, never on a connected display (a
copy that was cut off starts over). Nothing has to play first: compatible streams are copied, and only what the
receiver cannot decode is re-encoded — with the GPU through VAAPI when available
(several times real time), otherwise with libx264. Copies live in `~/.cache/beam/chromecast`
(`BEAM_CAST_CACHE` overrides; `BEAM_CAST_ENCODER=software` skips VAAPI), keyed by
the original's path, size and modification time; originals are never modified.
Delete that folder to reclaim space. Embedded subtitles are not carried over.

An unprepared file can also be played at once. Beam converts it ahead of anything
else (a copy being made at that moment starts over afterwards) and starts casting
when the first 10 seconds or so are done; what is on air stays on until then,
unless it is itself playing while converting. The row says **Playing while
converting**. There is no seeking until the whole video is converted; the first
seek after that reloads it from the finished copy, which takes a moment. **Cancel**
is not offered. The same conversion also writes the normal copy, so
the next time it plays like any prepared file; meanwhile the cache needs room
for it twice. If 10 seconds take longer than 8 to convert, Beam
does not risk a picture that stops: it asks you to play the video again once its
copy is ready. If the conversion fails during playback, the video ends early, where
it stopped. A cue that
starts later than the beginning needs its copy first, and **Auto next** still
passes over files without one. For a screening, prepare ahead.

Loading and seeking may take time. Embedded track selection, aspect/crop, speed,
blackout, standby images, monitor identification and confidence preview are local
output features and are hidden or ignored in wireless mode. Chromecast selects
its own tracks and display treatment. Stop/EOF use its idle screen, which Beam
cannot guarantee is black. Disconnect stops Beam's current media when the receiver
is reachable. Network loss cannot guarantee the remote picture stops immediately.

Automated coverage uses a simulated receiver and real local HTTP range requests.
Tests with a real Chromecast in December 2026 also verified playing while converting,
pause and resume, seeking while playing and paused, playing to the end, the finished
copy, a conversion that stops halfway, the message for a blocked port, and starting a
cue later than its beginning. Check picture, audio and reconnect behavior with the
intended receiver before use in a screening.

## Fire TV and DLNA TVs

Many smart TVs can play a video that another device sends them, with a standard called
DLNA. A Fire TV cannot by itself, but a receiver app adds it:
[Screenatic](https://screenatic.com) is free and is in the Amazon Appstore, also for Fire
TVs with Vega OS. Open the app and leave it open; the TV can be found only meanwhile.
On other TVs, look for DLNA, media sharing or a similar word in the network settings.

Choose **Wireless · DLNA TV** in the output selector, then search, connect and play as
with a [Chromecast](#chromecast). Files are prepared by the same rules and share the same
copies. This needs Python 3 and no package.

The TV's answers to the search are blocked by Omarchy's firewall, as is the TV when it
comes for the video. One rule opens port 45000 for both, UDP and TCP
(`BEAM_CAST_PORT` selects another port):

```sh
sudo ufw allow 45000 comment 'Beam DLNA'
```

To let in nothing but the TV, name its address, which then has to stay the same:
`sudo ufw allow from 192.168.1.40 to any port 45000`.

What differs from a Chromecast:

- **Volume.** Beam shows the TV's own volume when it connects, and changes it only when
  you move the slider or a video has a volume of its own. Your volume for connected
  displays comes back when you disconnect.
- **Starting later than the beginning, or paused.** DLNA has no such request. The video
  starts and is moved or paused at once, so the audience may see its first moment.
- **Seeking while paused.** Some receivers, such as Kodi, move only while they play. Beam
  then resumes the video for a moment and pauses it at the new place.
- **Mute.** A receiver that cannot be muted is turned down to nothing, and back.
- **Playing while converting** is offered only if the TV says that it knows HLS streams;
  otherwise play the video again when its copy is ready. That is so with Kodi.
- **Permission.** Some TVs ask on their screen whether this computer is allowed. Beam
  waits 30 seconds for an answer.
- **Seeking** goes to whole seconds.
- If somebody stops the video with the TV's remote, Beam stops too, and Auto next does
  not go on. If another device sends the TV a video, Beam disconnects and leaves it be.

Receivers differ in how well they follow the standard. Besides the automated tests, Beam
was tested in December 2026 with:

- Kodi on a real Chromecast with Google TV: finding it, playing, starting later,
  pausing, seeking while playing and paused, a converted file, playing to the end and
  stopping. A camera confirmed the picture; nobody listened to the sound.
- Kodi 21 on an emulated Android TV 11, on which Fire OS 8 is based.
- Kodi, gmediarender and Rygel on Linux.
- The DLNA code of Screenatic's Vega OS app running on a computer, behind a firewall
  with Omarchy's rules.

No Fire TV and no TV with DLNA of its own has been tried yet. Try yours before people
arrive.

### Trying it without a TV

[Kodi](https://kodi.tv) can stand in for one, on this computer or on another device of
the same network, such as an Android TV. In its settings, under **Services → UPnP / DLNA**, turn on **Enable
UPnP support** and **Allow remote control via UPnP**. Leave Kodi open and search for
receivers in Beam; no firewall rule is needed if both run on the same computer.

## Media controls and shortcuts

Beam implements [MPRIS](https://specifications.freedesktop.org/mpris/latest/) under `org.mpris.MediaPlayer2.beam`. Omarchy's normal media keys control the shell's selected player. MPRIS always describes the active item while it exists; private cue inspection never creates another media service. System Next/Previous preserve playing, paused or stopped intent. Row play and Play cue explicitly start playback.

| Key | Action |
| --- | --- |
| Space | Play / pause |
| B | Toggle blackout |
| S or Escape | Stop to standby. Escape first closes an open list, dialog or Settings, leaves the start field or cancels a drag; it also dismisses display identification |
| Left / Right | Seek backward / forward 5 seconds |
| Ctrl + Left / Right | Play previous / next video |
| M | Mute / unmute |
| Ctrl + O | Add media |
| ? | Show shortcuts |
| Q | Quit and close projection |

## Command line

```sh
beam film.mp4 short.mkv                       # Open Beam and add media, or open a playlist
beam check show.beam --json                   # Check that every file is readable, without a window
beam convert show.m3u8 show.beam --json       # Convert between .beam and .m3u8
beam --help
```

`check` returns 0 when all local media are readable. `convert` works without a display and keeps missing entries for later relinking; use a `.m3u8` output to export paths. With `--json` both print structured JSON, and errors go to stderr.

## Files, language and environment

| Path | Content |
| --- | --- |
| `~/.local/share/beam/session.json` | The playlist, settings and position in it, written shortly after each change and when Beam ends |
| `~/.local/share/beam/cast-env` | PyChromecast, when `bin/setup-chromecast` installed it |
| `~/.cache/beam/chromecast` | Copies prepared for wireless receivers; delete the folder to reclaim space |

Files are written atomically. A session file that turns out damaged is kept beside it as `session.json.damaged-…` before Beam starts a new one. Sessions from 0.1 and 0.2 open unchanged.

Omarchy language changes reload live. The [languages Beam has](#translations) cover the whole interface; others fall back to English.

| Variable | Effect |
| --- | --- |
| `BEAM_HWDEC` | mpv's `hwdec` value for the projection and the monitors; `no` decodes on the CPU |
| `BEAM_CAST_PORT` | TCP port the receiver fetches video from, and UDP port for finding DLNA TVs (45000) |
| `BEAM_CAST_PYTHON` | Python interpreter for wireless receivers; Chromecast needs PyChromecast in it |
| `BEAM_CAST_CACHE` | Folder for prepared copies |
| `BEAM_CAST_ENCODER=software` | Prepare copies without VAAPI |

For testing, `BEAM_STATE_FILE`, `BEAM_LANGUAGE_FILE` and `BEAM_THEME_DIRECTORY` override source paths. `BEAM_CAPTURE=/absolute/file.png` captures the controller and exits; `BEAM_CAPTURE_COMPACT=1`, `BEAM_CAPTURE_PREVIEW=1`, `BEAM_CAPTURE_SETTINGS=1` and `BEAM_CAPTURE_SHORTCUTS=1` select what it shows.

## Translations

| Language | Catalog in `src/i18n` | | Language | Catalog in `src/i18n` |
| --- | --- | --- | --- | --- |
| Arabic | `ar` | | Japanese | `ja` |
| Chinese (Simplified) | `zh-CN` | | Korean | `ko` |
| Chinese (Traditional) | `zh-TW` | | Polish | `pl` |
| Danish | `da` | | Portuguese (Brazil) | `pt-BR` |
| Dutch | `nl` | | Portuguese (Portugal) | `pt` |
| French | `fr` | | Russian | `ru` |
| German | `de` | | Spanish | `es` |
| Hindi | `hi` | | Turkish | `tr` |
| Indonesian | `id` | | Ukrainian | `uk` |
| Italian | `it` | | Vietnamese | `vi` |

A catalog is a JSON file from the English text to the translation. Counted texts have one form for each plural of the language. To correct one, edit the file and open a pull request, or [open an issue](https://github.com/jeancarlosg93/beam/issues) with the better wording.

To add a language:

1. Copy `src/i18n/en.json` to `src/i18n/CODE.json`, with the code from `omarchy language list`, and translate the values. A catalog without a region, such as `es`, serves every region of the language.
2. List it in `src/resources.qrc`.
3. Translate the entries in `pkgbuild/beam.desktop` and the metainfo and MIME files beside it.
4. Run `bin/test`. It finds missing texts, placeholders and plural forms, and words that do not fit the smallest window.

To see a language without changing the desktop's, write its code to a file and start Beam with `BEAM_LANGUAGE_FILE` set to that file.

## Building, testing and packaging

Building needs a C++17 compiler, make, pkg-config, Qt 6 base, declarative, Wayland and SVG, and the libmpv headers, which Arch ships in the mpv package. Running needs mpv **0.38+**, ffmpeg (including ffprobe) and xdg-desktop-portal with a file chooser backend. The tests also use dbus-run-session, gdbus (glib2) and Python 3; display setup uses Python 3 and hyprctl.

| Command | What it does |
| --- | --- |
| `bin/build` | Builds `build/beam`. Honours `CXXFLAGS`, `LDFLAGS` and `PREFIX`; stage the result with `make -C build INSTALL_ROOT=DIR install` |
| `bin/test [NAME…]` | Runs every check, or only the named Qt tests |
| `bin/install --user` | Installs under `~/.local` |
| `bin/install` | Builds and installs an Arch package with makepkg |
| `bin/install --setup-output` | Adds the no-dimming rule described under [Displays](#displays) |
| `bin/release` | Prepares the source archive, package and checksums in `dist/` from the committed tree, after the tests |

The version is written in `beam.pro`.

`bin/test` uses generated media, a private session bus and headless mpv to verify cue/live separation, identities, persistence and migration, device/track/aspect/volume settings, blackout, preview cleanup, display recovery, MPRIS and QML keyboard/mouse reorder. Each test runs in its own process with its own home and bus, a few at a time. Separate checks cover the finished program (single instance, signals, crashes, nothing left running), the translations, every language in the smallest window, and display setup against temporary configurations. GitHub CI builds and runs all of it on Arch Linux.

Chromecast tests run offline: a synthetic helper verifies the driver protocol, process failures and reconnects; Python tests cover discovery filtering, connection setup, playback controls, load failures, status isolation, cleanup, LAN address selection and private HTTP media serving. Run them alone with `python3 tests/chromecast_test.py`; neither PyChromecast nor a receiver is needed. `python3 tests/dlna_test.py` does the same for DLNA with a simulated TV that can be as awkward as real ones.

Physical display placement, speaker routing and real receivers need checks with the hardware; see the [0.2 verification record](specs/beam-0.2-status.md).

### Output driver boundary

`src/outputdriver.h` defines the remote-output contract independently of queue
editing and mpv IPC. `CastOutput` supervises an isolated helper process, which is
`chromecast.py` or `dlna.py`; both use the media server in `castserver.py`. Their
newline-delimited JSON commands are `discover`, `connect`, `play`, `pause`, `seek`,
`volume`, `stop`, and `disconnect`. Events report devices, connection, status and
errors. Each load has a unique request identity, so late completion events cannot
advance a newer cue. The helper owns device discovery, local-media serving,
receiver playback and connection loss; `Backend` owns cue/live identity, playlist
policy and persistence. The existing local mpv path remains separate.

A further protocol, such as Roku's, is another helper that speaks the same JSON, an
output type in `Backend::setOutputMode` and the selector. When it connects, a helper
says what its receiver can do: `fixedVolume`, `volume` (the receiver's own, which Beam
then adopts) and `streams` (it plays a video that is still being converted). The
wireless controls deliberately expose only what all receivers have in common.
