# Beam 0.5.0

Beam runs a screening from one window: the audience sees only the video, fullscreen on the display you choose, while you cue the next one in private. This release makes Chromecast quicker to start and easier to set up.

## Play while converting

A video that a Chromecast cannot play used to need converting from beginning to end first. Now you press play, and it starts once the first 10 seconds or so are ready. Beam converts the rest while it plays.

- **The next time it plays at once.** The same conversion also saves the usual copy.
- **What is on stays on** until the new video is ready, unless that one is still being converted itself.
- **No seeking until the whole video is converted.** The playlist row shows how far it is.
- **If your computer is not fast enough**, Beam makes the copy first and asks you to play the video again, as before. A picture that stops in front of the audience is worse than a wait.

A video that starts later than its beginning still needs its copy first, and Auto next passes over videos without one. For a screening, **Prepare all** ahead of time is still the safest.

## When the firewall is in the way

A Chromecast fetches the video from your computer, and Omarchy's firewall blocks that until you open the port:

```sh
sudo ufw allow 45000/tcp comment 'Beam Chromecast'
```

Without it, Beam used to say only that loading had timed out. Now it notices that the Chromecast never arrived, and shows the command.

## Installing and updating

On Omarchy (x86_64), up to date with Qt 6.12. It goes into `~/.local`, so it needs no admin rights:

```sh
mkdir -p ~/.local && curl -fL https://github.com/jeancarlosg93/beam/releases/download/v0.5.0/beam-0.5.0-1-$(uname -m).pkg.tar.zst | tar --zstd -xf - -C ~/.local --strip-components=1 --keep-directory-symlink --no-overwrite-dir usr
```

Or with pacman, which installs for every user and brings mpv and Qt along on Arch Linux without Omarchy:

```sh
curl -LO https://github.com/jeancarlosg93/beam/releases/download/v0.5.0/beam-0.5.0-1-x86_64.pkg.tar.zst
sudo pacman -U beam-0.5.0-1-x86_64.pkg.tar.zst
```

On aarch64, or to build it yourself, use `bin/install` or `bin/install --user` from the source, or `makepkg -si` with the `PKGBUILD` below. A copy in `~/.local` comes before the packaged one, so remove it if you switch. Sessions and playlists from earlier versions open unchanged.

Playing while converting, pausing, seeking and the firewall message were tried with a real Chromecast, using short test clips. The automated checks use a headless player, a virtual display and a simulated receiver. Check picture, sound and Chromecast with the equipment you will use before relying on them.
