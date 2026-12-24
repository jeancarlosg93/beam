# Beam 0.3.0

Beam runs a screening from one window: the audience sees only the video, fullscreen on the display you choose, while you cue the next one in private. This is its first published release, and it is about trust: Beam should be the part of a screening nobody has to think about.

## Reliability

- **A crashed output opens again** where it was, with the same position, pause and blackout, and Beam says so. One that keeps crashing stays closed. An output that stops responding is reported instead of showing a frozen frame as if it played.
- **Nothing keeps playing without Beam.** Logging out, `kill` or a crash of Beam itself now also ends the audience player and every helper, and the session is written first where possible.
- **A damaged session is kept**, not replaced by an empty one, and the message says where. The same goes for a session that cannot be read.
- **One Beam at a time.** Opening Beam or a file again shows the running window and adds the file there. Two copies used to overwrite each other's playlist.
- **Auto next** passes over files that are missing or cannot be played, and Next and Previous no longer get stuck in front of a missing one.
- The end of one video can no longer stop the video started a moment later, and a Play that failed no longer goes off by itself with the next projection.
- Missing sound is reported: if the audio output cannot be opened, Beam says so at once.

## At the controls

- Escape closes an open list, dialog or Settings, and leaves the start field, before it stops anything.
- Blackout, pause and the other keys work while the cursor is in the start field.
- Quick presses of Left and Right add up. The timeline stays under the pointer while it is held, and letting go never moves a video that started in the meantime.
- Clicks and drags are no longer lost when a file finishes being inspected.
- Dropping or opening a `.beam` or `.m3u` file opens that playlist, after asking about unsaved changes.
- M3U files may contain `file://` addresses and names with colons, and those in Latin-1 open too. Standby images may have `#` or `%` in their path.

## Speed

Measured on one desktop with generated media, 0.2 against 0.3:

| | 0.2 | 0.3 |
| --- | --- | --- |
| Open a session of 200 files, everything known | 27 s | 3.8 s the first time, 0.1 s after |
| Reorder a row, 500 items | 233 ms | 2 ms |
| Select a row, 500 items | 215 ms | 4 ms |
| Drag a cue's start point, 500 items | 183 ms | 1.5 ms |
| Drag the volume, 500 items | 60 ms | 0.5 ms |
| Disconnect a Chromecast that answers slowly | window frozen for 1.5 s | immediate |
| Beam's own CPU use while a video plays, Preview off | 8 % | 2 % |
| The same with Preview on | 24 % | about 13 % |

Media details are remembered next to the session, so files are only inspected again when they change. Video is decoded on the GPU where that is safe, which leaves room for 4K.

## Security

A playlist from someone else could make the private preview overwrite files, by hiding player options in a track setting. Playlists are now checked when they are opened and settings can no longer carry options. Names from files and the network are always shown as plain text.

## Packages

- The package contains AppStream metadata and a `.beam` file type, and lists Chromecast support (`python-pychromecast`) as an optional dependency.
- `beam --help` and `beam --version` work without a display.
- `bin/build` honours `CXXFLAGS`, `LDFLAGS` and `PREFIX`; `bin/release` only packages committed files and checks that the version agrees everywhere.

## Installing and updating

On Omarchy (x86_64), up to date with Qt 6.12. It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.3.0/beam-0.3.0-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Or with pacman, which installs for every user and brings mpv and Qt along on Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.3.0/beam-0.3.0-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.3.0-1-x86_64.pkg.tar.zst
```

On aarch64, or to build it yourself, use `bin/install` or `bin/install --user` from the source, or `makepkg -si` with the `PKGBUILD` below. A copy in `~/.local` comes before the packaged one, so remove it if you switch. Sessions and playlists from 0.1 and 0.2 open unchanged.

Automated checks use a headless player, a virtual display and a simulated receiver. Check picture, sound and Chromecast with the equipment you will use before relying on them.
