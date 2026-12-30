# Beam 0.6.1

A small release with one fix. Everything else is as in [0.6.0](https://github.com/jeancarlosg93/beam/blob/master/docs/release-0.6.0.md), which added Fire TVs and DLNA TVs.

## Nothing left running after a crash

Beam starts other programs, such as mpv for the picture, and they are meant to end with it however it ends. If Beam crashed or was killed at the very moment it was starting one, a stuck copy of Beam could stay behind until you logged out or ended it yourself. Now nothing stays behind. Closing Beam normally was not affected.

## Installing and updating

On Omarchy (x86_64), up to date with Qt 6.12. It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.6.1/beam-0.6.1-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Or with pacman, which installs for every user and brings mpv and Qt along on Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.6.1/beam-0.6.1-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.6.1-1-x86_64.pkg.tar.zst
```

On aarch64, or to build it yourself, use `bin/install` or `bin/install --user` from the source, or `makepkg -si` with the `PKGBUILD` below. A copy in `~/.local` comes before the packaged one, so remove it if you switch. Sessions and playlists from earlier versions open unchanged.
