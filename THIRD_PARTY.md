# Third-party software

Beam's own code is under the [MIT licence](LICENSE). This file lists the work of others it contains or uses.

## Code included in Beam

`src/translator.cpp`, `src/translator.h`, `src/theme.cpp` and `src/theme.h` are adapted from [Omacut](https://github.com/omacom/omacut), which shares them with [Monologue](https://github.com/omacom/monologue). The plural rules in the translator are those of `Plural.js` in [Omarchy](https://github.com/omacom/omarchy)'s shell. All three are by David Heinemeier Hansson and under the MIT licence:

> MIT License
>
> Copyright (c) 2026 David Heinemeier Hansson
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

## Libraries Beam links to

Beam uses the copies installed on your system. None are included in its packages.

| Library | Used for | Licence |
| --- | --- | --- |
| [Qt 6](https://www.qt.io) base, declarative, SVG and Wayland | Interface, D-Bus, processes | LGPL-3.0, GPL-3.0 or commercial |
| [libmpv](https://mpv.io) | The cue and output monitors | GPL-2.0-or-later and LGPL-2.1-or-later, as built by Arch Linux |

The MIT licence is compatible with these. The source of every released package is in the same release.

## Programs Beam runs

These are separate programs, installed as dependencies.

| Program | Used for | Licence |
| --- | --- | --- |
| [mpv](https://mpv.io) | Playing to the audience | GPL-2.0-or-later and LGPL-2.1-or-later |
| [FFmpeg](https://ffmpeg.org) (ffmpeg, ffprobe) | Media details, stills, Chromecast copies | GPL-3.0, as built by Arch Linux |
| [xdg-desktop-portal](https://flatpak.github.io/xdg-desktop-portal/) | File dialogs | LGPL-2.1-or-later |
| [Python 3](https://www.python.org) | The Chromecast helper, and display setup | PSF-2.0 |

## Optional, for Chromecast

Installed separately, from Arch Linux or by `bin/setup-chromecast` from PyPI.

| Package | Licence |
| --- | --- |
| [PyChromecast](https://github.com/home-assistant-libs/pychromecast) | MIT |
| [zeroconf](https://github.com/python-zeroconf/python-zeroconf) | LGPL-2.1-or-later |
| [protobuf](https://github.com/protocolbuffers/protobuf) | BSD-3-Clause |
| [casttube](https://github.com/ur1katz/casttube) | MIT |
| [ifaddr](https://github.com/ifaddr/ifaddr) | MIT |
| [requests](https://github.com/psf/requests) | Apache-2.0 |

Chromecast is a trademark of Google LLC. Beam is not affiliated with Google, Omarchy or any project named here.
