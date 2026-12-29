# Beam 0.6.0

Beam runs a screening from one window: the audience sees only the video, fullscreen on the display you choose, while you cue the next one in private. Until now it could play wirelessly only to a Chromecast. This release adds Fire TVs, and TVs that know DLNA.

## Play to a Fire TV or a DLNA TV

Many smart TVs can play a video that another device sends them, with a standard called DLNA. Choose **Wireless · DLNA TV** in the output selector, then search, connect and play as with a Chromecast. It needs no extra package.

A Fire TV cannot do this by itself, but a receiver app adds it. [Screenatic](https://screenatic.com) is free and is in the Amazon Appstore. Open it on the TV and leave it open while you use Beam.

- **Videos the TV cannot play are converted**, by the same rules as for a Chromecast. A copy made for one works for the other.
- **Playing while converting** is offered only if the TV says that it can. Otherwise Beam asks you to play the video again when its copy is ready.
- **A video that starts later than its beginning, or paused,** may show its first moment to the audience. DLNA has no way to ask for that beforehand.
- **Your TV's volume is left as it is** until you move the slider, or a video has a volume of its own.

The [guide](https://github.com/jeancarlosg93/beam/blob/master/docs/guide.md#fire-tv-and-dlna-tvs) has the details, and a way to try it without a TV.

## Open the firewall for it

Omarchy's firewall blocks the TV's answer when Beam searches, and the TV again when it comes for the video. One rule lets both in:

```sh
sudo ufw allow 45000 comment 'Beam DLNA'
```

If you opened the port for a Chromecast before, you still need this one: that rule covers only TCP, and the answers to the search use UDP.

## Media keys while a video loads

While a Chromecast was still loading a video, Beam ignored the Pause key, and the Play key paused the video. Now both do what they say.

## Installing and updating

On Omarchy (x86_64), up to date with Qt 6.12. It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.6.0/beam-0.6.0-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Or with pacman, which installs for every user and brings mpv and Qt along on Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.6.0/beam-0.6.0-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.6.0-1-x86_64.pkg.tar.zst
```

On aarch64, or to build it yourself, use `bin/install` or `bin/install --user` from the source, or `makepkg -si` with the `PKGBUILD` below. A copy in `~/.local` comes before the packaged one, so remove it if you switch. Sessions and playlists from earlier versions open unchanged.

DLNA was tried with Kodi on a real Chromecast with Google TV, using short test clips: playing, starting later, pausing, seeking and a converted file. A camera confirmed the picture; nobody listened to the sound. **No Fire TV and no TV with DLNA of its own has been tried yet**, only Kodi on an emulated Android TV and the code of Screenatic's app on a computer. If you have one, [say how it went](https://github.com/jeancarlosg93/beam/issues). Check picture and sound with the equipment you will use before relying on them.
