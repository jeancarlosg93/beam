# Beam

**Play videos on a second monitor, TV or projector, and run it all from one window.** Everyone else sees only the video, fullscreen. You prepare the next one in private.

https://github.com/user-attachments/assets/39a48f17-fe75-4d1b-b71f-d3c8f3010e39

<sub>Film clips, cropped to 16:9: [Sintel](https://durian.blender.org) and [Big Buck Bunny](https://peach.blender.org) © Blender Foundation, [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). [Sprite Fright](https://studio.blender.org/projects/sprite-fright/) © Blender Studio, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Music made with Suno.</sub>

![Beam in a dark theme: the next video cued on the left, the audience output on the right, the playlist below](docs/screenshots/dark.png)

Beam is a desktop app for [Omarchy](https://omarchy.org), made for film nights, classrooms, talks and events: any time a laptop feeds a bigger screen, over a cable or your network. [mpv](https://mpv.io) plays the video; Beam is the control desk in front of it. It follows your Omarchy theme and language live.

[What's new](#whats-new) · [Install](#install) · [First screening](#first-screening) · [Shortcuts](#shortcuts) · [Guide](docs/guide.md) · [Release notes](docs/release-0.6.0.md) · [Credits](#credits)

## What's new

- **0.6: Fire TVs and DLNA TVs.** Beam can now play to them over your network, not only to a Chromecast. A Fire TV needs a free receiver app. No Fire TV and no TV with DLNA of its own has been tried yet: if you have one, [say how it went](https://github.com/jeancarlosg93/beam/issues). [Release notes](docs/release-0.6.0.md)
- **0.5: No more waiting for a whole conversion.** A video that a Chromecast cannot play as it is now starts once the first 10 seconds or so are converted. Beam converts the rest while it plays, if your computer is fast enough. [Release notes](docs/release-0.5.0.md)
- **0.4: 19 more languages.** Beam speaks 21, and changes with the one you pick in Omarchy. [Release notes](docs/release-0.4.0.md)

## What it does

**Cue in private, play on purpose**
- Pick the next video, its start point, audio and subtitle track, aspect and volume without touching what is on air.
- Watch both the cue and the output in real time, on two monitors inside the window.
- Nothing you prepare reaches the audience until you play it. **Auto next** runs the list by itself when you want that.

**Keep the room looking right**
- Black out the picture at once with `B`, with or without sound, and come back where you were.
- Show a black screen or your own standby image between videos.
- Choose which monitor, TV or projector to use, identify displays, show a test pattern, and choose the sound device.
- The projection has no controls or on-screen messages, and leaves your own mpv configuration and scripts out.

**Playlists**
- Drag to reorder, repeat, change speed, and see the total running time.
- Save as `.beam`, or import and export M3U and M3U8. Relink files that moved.
- Your playlist is still there the next time you open Beam. Playlists of hundreds of videos stay quick.

**Play to a Chromecast, a Fire TV or a DLNA TV**
- Send the playlist to a receiver on your network and control it from the same window.
- Videos the receiver cannot play are converted, on the GPU where possible: ahead of time, or while they play if your computer is fast enough. Your originals are never changed.

**Made for the live moment**
- If the player crashes, Beam opens it again at the same position, paused or blacked out as it was.
- If the display is unplugged, projection closes; it never jumps to another screen.
- Missing or unplayable files are passed over by Auto next, and Beam says so.
- Media keys, and anything else that speaks MPRIS, can control it.

| Light theme | Blackout |
| --- | --- |
| ![Beam in a light theme](docs/screenshots/light.png) | ![Beam with the audience picture blacked out](docs/screenshots/preview.png) |

## Install

On Omarchy (x86_64). It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.6.0/beam-0.6.0-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Then open **Beam** from the launcher. Omarchy already has everything Beam needs; update your system first if its Qt is older than 6.12. To update Beam, run the command of the newer release.

Optional extras:

```sh
# Offer Beam for videos and playlists in the file manager
update-desktop-database ~/.local/share/applications; update-mime-database ~/.local/share/mime

# Play to a Chromecast, which fetches the video from your computer:
# Omarchy's firewall blocks that until you open the port
sudo pacman -S python-pychromecast
sudo ufw allow 45000/tcp comment 'Beam Chromecast'

# Play to a Fire TV or a DLNA TV, whose answers to the search are blocked too
sudo ufw allow 45000 comment 'Beam DLNA'
```

A Fire TV also needs a DLNA receiver app; [the guide](docs/guide.md#fire-tv-and-dlna-tvs) says how to set it up.

### Other ways

**OmaStore** also installs without admin rights, and keeps Beam up to date: search for **Beam** in [OmaStore](https://github.com/KitsuneForgering/OmaStore).

**pacman** installs for every user and brings mpv and Qt along, which suits Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.6.0/beam-0.6.0-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.6.0-1-x86_64.pkg.tar.zst
```

**From source**, also on aarch64:

```sh
sudo pacman -S --needed base-devel git qt6-base qt6-declarative qt6-wayland qt6-svg mpv ffmpeg xdg-desktop-portal
git clone https://github.com/jeancarlosg93/beam.git
cd beam
bin/install --user      # into ~/.local; plain bin/install makes a pacman package
```

Use one way at a time: a copy in `~/.local` is started before one from pacman. Checksums are on the [release page](https://github.com/jeancarlosg93/beam/releases/latest).

Beam needs a Wayland desktop. It is developed on Omarchy with Hyprland; other desktops have not been tried.

### Remove

With pacman, `sudo pacman -R beam`. From `~/.local`:

```sh
cd ~/.local && rm -r bin/beam share/licenses/beam share/applications/beam.desktop \
  share/icons/hicolor/scalable/apps/beam.svg share/mime/packages/io.github.jeancarlosg93.beam.xml \
  share/metainfo/io.github.jeancarlosg93.beam.metainfo.xml
```

Your playlist and settings stay in `~/.local/share/beam` until you delete that folder.

## First screening

1. **Add media**, drop files on the window, or run `beam film.mp4`.
2. Choose the monitor, TV or projector and **Start projection**. The audience sees the standby screen. To play over your network instead, [set up a Chromecast](docs/guide.md#chromecast) or [a Fire TV or DLNA TV](docs/guide.md#fire-tv-and-dlna-tvs).
3. Click a video to cue it, and set where it starts.
4. **Play cue**. Pause holds the picture, Stop returns to standby, **End projection** closes it.

Try it with your screen, speakers or wireless receiver before people arrive.

## Shortcuts

| Key | Action |
| --- | --- |
| Space | Play / pause |
| B | Blackout |
| S or Escape | Stop to standby; Escape closes an open list, dialog or Settings first |
| Left / Right | Back / forward 5 seconds |
| Ctrl + Left / Right | Play previous / next video |
| M | Mute |
| Ctrl + O | Add media |
| ? | Show shortcuts |
| Q | Quit and close projection |

## Good to know

- Beam plays local files; web addresses are not supported.
- Blackout, standby images, speed, track choice and aspect work on connected displays, not on wireless receivers.
- The automated tests use a headless player, a virtual display and simulated receivers. A real Chromecast was last tried in December 2026. DLNA was tried then with Kodi on a real Chromecast with Google TV, and with simulated TVs. **No Fire TV and no TV with DLNA of its own has been tried yet.**
- Beam speaks the language you pick in Omarchy: English, Arabic, Chinese (Simplified and Traditional), Danish, Dutch, French, German, Hindi, Indonesian, Italian, Japanese, Korean, Polish, Portuguese (Portugal and Brazil), Russian, Spanish, Turkish, Ukrainian or Vietnamese. Any other shows English. Does something read wrong in yours? [Corrections](docs/guide.md#translations) are welcome.

The [guide](docs/guide.md) explains every setting, the command line, the files Beam keeps, and how to build, test and package it. Found a problem? [Open an issue](https://github.com/jeancarlosg93/beam/issues).

## Credits

Beam stands on other people's work:

- **[Omacut](https://github.com/omacom/omacut)** and **[Monologue](https://github.com/omacom/monologue)** by David Heinemeier Hansson (MIT). Beam's live theme and translation code is adapted from these Omarchy apps, and its controls follow the look of [Omarchy](https://github.com/omacom/omarchy)'s own shell.
- **[mpv](https://mpv.io)** and libmpv play every video, for the audience and in the two monitors.
- **[FFmpeg](https://ffmpeg.org)** reads media details, makes stills, and converts videos for wireless receivers.
- **[Qt 6](https://www.qt.io)** draws the interface.
- **[PyChromecast](https://github.com/home-assistant-libs/pychromecast)** (optional) talks to Chromecast receivers.

[THIRD_PARTY.md](THIRD_PARTY.md) has their licences and the notices that go with the adapted code.

## License

[MIT](LICENSE). Beam is an independent project, not affiliated with Omarchy, and unrelated to the TV remote that used to be called Beam and is now [Rimokon](https://github.com/eyadsibai/rimokon).
