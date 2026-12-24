# Beam 0.4.0

Beam runs a screening from one window: the audience sees only the video, fullscreen on the display you choose, while you cue the next one in private. This release makes it speak your language.

## Languages

Beam was in English and Danish. It now has 19 more:

- **Europe and the Americas:** Dutch, French, German, Italian, Polish, Portuguese (Portugal and Brazil), Russian, Spanish and Ukrainian.
- **Asia and the Middle East:** Arabic, Chinese (Simplified and Traditional), Hindi, Indonesian, Japanese, Korean, Turkish and Vietnamese.

There is nothing to set: Beam uses the language you pick in Omarchy and changes with it while it is open. The launcher, the software centre and the `.beam` file type are translated too.

The new translations are complete, but native speakers have not read them yet. If something reads wrong in yours, [corrections are welcome](https://github.com/jeancarlosg93/beam/blob/master/docs/guide.md#translations).

## In every language

- **Arabic runs from right to left**, the whole window and its dialogs. Timelines and the playback buttons still run from left to right, like the arrow keys.
- **Controls keep their words in the smallest window.** Longer texts used to push part of the window out of view with Chromecast, in Danish too. Now the information around the controls gives way first.
- Long settings take a second line instead of losing their end.
- Percentages, plurals and capitals follow the rules of each language.

## Installing and updating

On Omarchy (x86_64), up to date with Qt 6.12. It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.4.0/beam-0.4.0-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Or with pacman, which installs for every user and brings mpv and Qt along on Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.4.0/beam-0.4.0-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.4.0-1-x86_64.pkg.tar.zst
```

On aarch64, or to build it yourself, use `bin/install` or `bin/install --user` from the source, or `makepkg -si` with the `PKGBUILD` below. A copy in `~/.local` comes before the packaged one, so remove it if you switch. Sessions and playlists from earlier versions open unchanged.

Automated checks use a headless player, a virtual display and a simulated receiver. Check picture, sound and Chromecast with the equipment you will use before relying on them.
