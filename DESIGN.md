---
name: Beam
description: A Preview / Program projection controller on Omarchy 4.6's shell kit, following the live desktop theme.
colors:
  accent-fallback: "#FFD60A"
  background-fallback: "#0e0e10"
  foreground-fallback: "#eeeeef"
  muted-foreground-fallback: "#b6b6bf"
  red-fallback: "#ef667a"
  media-black: "#000000"
  media-white: "#ffffff"
  media-blackout-red: "#ff5c6c"
  media-badge-scrim: "#000000b8"
  modal-scrim: "#00000099"
typography:
  heading:
    fontFamily: "monospace"
    fontSize: "16px"
    fontWeight: 600
  title:
    fontFamily: "monospace"
    fontSize: "14px"
    fontWeight: 600
  body:
    fontFamily: "monospace"
    fontSize: "12px"
    fontWeight: 400
  label:
    fontFamily: "monospace"
    fontSize: "11px"
    fontWeight: 600
    letterSpacing: "1.2px"
  slate:
    fontFamily: "monospace"
    fontSize: "14px"
    fontWeight: 600
rounded:
  control-fallback: "0px"
  control-max: "4px"
  chip-max: "3px"
  track: "2px"
  pill: "9999px"
spacing:
  hairline: "1px"
  xs: "4px"
  sm: "6px"
  md: "8px"
  inner-gutter: "14px"
  gutter: "18px"
  section: "22px"
components:
  header:
    height: "52px"
    padding: "0px 14px 0px 18px"
  button:
    rounded: "{rounded.control-max}"
    height: "28px"
    padding: "6px 10px"
    typography: "{typography.body}"
  button-primary:
    backgroundColor: "{colors.accent-fallback}"
    rounded: "{rounded.control-max}"
    height: "28px"
    padding: "6px 10px"
  button-tool:
    rounded: "{rounded.control-max}"
    height: "26px"
    typography: "{typography.label}"
  icon-button:
    rounded: "{rounded.control-max}"
    size: "28px"
  take-button:
    backgroundColor: "{colors.accent-fallback}"
    rounded: "{rounded.pill}"
    size: "44px"
  transport-play:
    backgroundColor: "{colors.foreground-fallback}"
    textColor: "{colors.background-fallback}"
    rounded: "{rounded.pill}"
    size: "40px"
  combo-box:
    rounded: "{rounded.control-max}"
    height: "28px"
    padding: "0px 28px 0px 10px"
  combo-popup:
    backgroundColor: "{colors.background-fallback}"
    rounded: "{rounded.control-max}"
    padding: "2px"
  text-field:
    rounded: "{rounded.control-max}"
    height: "26px"
    padding: "0px 8px"
  toggle:
    rounded: "{rounded.pill}"
    width: "38px"
    height: "20px"
  slider:
    rounded: "{rounded.track}"
    height: "24px"
  monitor-well:
    backgroundColor: "{colors.media-black}"
    textColor: "{colors.media-white}"
    rounded: "{rounded.control-max}"
  monitor-badge:
    backgroundColor: "{colors.media-badge-scrim}"
    textColor: "{colors.media-white}"
    rounded: "{rounded.chip-max}"
    padding: "3px 7px"
  playlist-row:
    rounded: "{rounded.control-max}"
    height: "44px"
  shell-popup:
    backgroundColor: "{colors.background-fallback}"
    rounded: "{rounded.control-max}"
    padding: "18px"
  settings-drawer:
    backgroundColor: "{colors.background-fallback}"
    width: "440px"
    padding: "10px 16px 16px 20px"
  keycap:
    rounded: "{rounded.control-max}"
    padding: "3px 7px"
    typography: "{typography.label}"
---

# Design System: Beam

## Overview

**Creative North Star: "Two Monitors and a Take"**

Beam is a broadcast-style operator panel drawn in Omarchy 4.6's shell kit. The window is two monitors side by side, a private Cue on the left and the audience's Output on the right, with one round accent Take between them. Nothing reaches the screen until Take, and the interface makes that legible: the Cue well is quiet and labeled private; the Output well carries the accent frame, tally dot and progress only while the audience is actually seeing media. Transport, playlist and toggles sit below as a calm, dense work surface.

Every colour, the base type size, the corner radius and whether anything moves at all are read from the desktop live. Colours come from `~/.local/state/omarchy/current/theme/colors.toml`, base size from `shell.toml` (`base-size`, clamped 8 to 24), corners from Hyprland's effective `decoration:rounding` (capped at 4px inside Beam), and motion from Hyprland's `animations:enabled`. The frontmatter holds only the fallbacks Beam uses when those sources are missing (the dark fallback palette, 12px base, square corners) and the fixed media-well colours that never follow the theme. Light themes and dark themes are equally native; the rendered review set uses Catppuccin Latte and Tokyo Night.

Controls are borderless at rest and speak through alpha state fills of the foreground. Accent is spent on four things only: the primary action in a region, the cue selection, the on-air signal, and focus. Red is spent only on Blackout and errors. Motion follows the shell's grammar: one ease-out curve, short durations, a small press scale, and zero milliseconds everywhere when Hyprland animations are off.

**Key Characteristics:**
- Preview / Program layout: two equal 16:9 black monitor wells with a round accent Take between them.
- Omarchy 4.6 shell kit: borderless controls, foreground alpha state fills, 1px form borders, 2px accent-bordered popups.
- Live theme: palette, base size, rounding and the animations toggle all follow the desktop without restart.
- Monospace at the shell type scale, one face for everything.
- Flat: depth comes from tonal fills, hairline rules and accent outlines, never shadows.
- Motion that explains state (Take ghost, Blackout iris, slate crossfade, tally pulse) and disappears entirely when animations are off.

## Colors

A live, theme-owned palette spent sparingly: neutrals carry the window, one accent carries attention, red carries danger, and the monitor wells stay true black in every theme.

### Primary
- **Theme Accent** (`theme.accent`, fallback `{colors.accent-fallback}`): the one solid primary action per region (Start projection, Connect, empty-state Add media, Save in the discard dialog), the Take disc, the cued playlist row (accent at .16), the on-air Output frame, tally dot and live badge, the timeline fill and live row progress, current option text in dropdowns, popup borders, focus rings, section labels and the checked toggle track. Text on an accent fill is `theme.accentForeground`, black or white chosen by WCAG relative luminance (threshold .179).

### Secondary
- **Theme Red** (`theme.colors.red`, fallback `{colors.red-fallback}`): Blackout only (checked Blackout button fill, red Output frame, red tally, red route dot) and errors (error band text over red at .10, missing-file titles, failed Chromecast preparation notes). On a filled red button the text is white on light themes and the theme background on dark themes.
- **Theme Yellow** (`theme.colors.yellow`, falls back to the accent): the moved-row glow at .18, the one place a second palette hue appears.

### Neutral
- **Theme Background** (`theme.colors.background`, fallback `{colors.background-fallback}`): window, popups, drawer, and the glyph colour on the filled transport Play disc.
- **Theme Foreground** (`theme.colors.foreground`, fallback `{colors.foreground-fallback}`): text, icons, and the base of every alpha state fill, rule and border.
- **Theme Muted Foreground** (`theme.colors.light_foreground`, fallback `{colors.muted-foreground-fallback}`): secondary text (paths, durations, times, field labels, notes), idle monitor labels, row numbers, and the route dot while projecting with nothing on air.
- **Media Black / Media White** (`{colors.media-black}`, `{colors.media-white}`): the monitor wells, the Take ghost and the standby thumbnail. Slate detail text is white at .72; the well's progress track is white at .18.
- **Media Blackout Red** (`{colors.media-blackout-red}`): the BLACKOUT word and blackout slate title inside a well, fixed because the well is always black.
- **Media Badge Scrim** (`{colors.media-badge-scrim}`, black at 72%): the corner badge on an idle well. **Modal Scrim** (`{colors.modal-scrim}`, black at 60%): behind the drawer and dialogs.

### Named Rules
**The State Fill Rule.** Interactive surfaces are tinted foreground, never new colours: rest 0 (or .04 when the control must read as a field or a lone bordered action), hover and keyboard focus .08, checked or highlighted .18, pressed .22. Form borders are foreground at .4 (hover .25, disabled .16). Hairline rules are foreground at .12; the drawer edge at .20.

**The Accent Wash Rule.** Selection is accent at .16 (the cued row, and the cue chip in settings that mirrors it). A solid accent fill is reserved for one primary action per region and the Take disc.

**The Red Means Dark Rule.** Red appears only when the audience's picture is being withheld (Blackout) or something has failed. It is never decoration and never a hover.

**The True Black Well Rule.** Monitor wells are black with white slate text in every theme, so the operator reads the picture, not the chrome.

## Typography

**Display Font:** none; Beam has no display face.
**Body Font:** system `monospace` alias (the Omarchy shell font)
**Label/Mono Font:** the same `monospace`

**Character:** One monospace face at the shell's scale, differentiated by size steps and DemiBold weight, never by a second family. Numerals that change (times, volume, durations) use tabular figures (`tnum`).

### Hierarchy
All sizes derive live from `theme.fontSize` (shell `base-size`); frontmatter values are at the 12px fallback.
- **Heading** (600, base × 1.33): the "Beam" wordmark, the Settings drawer title, the Keyboard shortcuts dialog title.
- **Title** (600, base × 1.17): dialog titles and the empty-playlist headline.
- **Body** (400 or 600, base): controls, playlist titles (600 when cued or live), the monitor title lines, labels.
- **Label** (600, max(11, base × .92), 1.2px tracking, uppercase by the rules of the language, no tracking where letters join as in Arabic and Hindi): section labels (Playlist and Settings sections, in accent) and monitor labels (Cue, Output; muted when idle, accent on air, red on blackout). At the same size without the caps treatment it sets small text: paths, row durations, notes, compact tool buttons, keycaps, well badges and slate detail.
- **Slate** (600, base + 2): the one-message title centred in a monitor well; the BLACKOUT word is Bold (700) with 2px tracking.

### Named Rules
**The One Face Rule.** Everything is set in the shell monospace. Hierarchy comes from the five steps above and weight 600, never from a second family or a size outside the scale.

**The Label Names a Region Rule.** Uppercase tracked labels name a working region (a monitor, the playlist, a settings group), open that region (inline in a monitor's tool row, or heading a settings group), and never stand as a decorative line above a headline.

## Layout

A single window, default 960 × 740 and minimum 620 × 540, laid out as a vertical stack: a 52px header; a hairline rule; an error band that opens only when needed; the monitor stage; the transport row; a rule; the playlist header and list, which takes all remaining height (at least 96px); a rule; and a 40px toggles footer.

Horizontal gutters are 18px on the leading edge and 14px on the trailing edge where the row ends in icon buttons (header, transport, playlist header, footer), 18px on both sides around the monitors. The playlist list is inset 10px so its row fills sit just inside the gutter.

The monitor stage is three columns: Cue, a 76px Take column, Output, separated by 8px. Each well keeps a true 16:9 picture: its height is the smaller of the column width × 9/16 and 55% of the window height left after 330px of chrome, never below 84px; when height is scarce the well narrows and centres rather than distorting. The Take disc is vertically centred on the wells. Each monitor stacks a 28px label-and-tools row, the well, a 28px title line, and its scrubber (private start under Cue, live elapsed and scrubber under Output).

Spacing runs in small steps: 4px inside tool rows, 6px between related controls and monitor parts, 8px between independent controls, 14 to 18px gutters, 22px between settings sections. The Settings drawer slides from the trailing edge, `min(440, window − 40)` wide; dialogs are centred, `min(460–500, window − 48)` wide.

The whole layout mirrors for right-to-left languages (`LayoutMirroring` on the root, inherited by children, and again on the content of each popup, which does not inherit it): columns, the drawer's edge, the volume sliders, toggle knobs, combo indicators and the Take arrow, which always points from Cue to Output. Time does not mirror. The transport buttons, the cue scrubber, the timeline and the progress tracks run left to right in every language, as the Left and Right keys do.

Titles, paths and device names keep the direction of their own letters but start on the layout's leading edge, with an explicit `AlignLeft` that mirroring flips.

At the minimum width the words on controls stay whole in every language, and the information around them gives way: the playlist header drops its label, then the running time, then elides the name; the header dropdowns, the monitor detail and the Standby button elide; a long toggle label in Settings takes a second line.

### Named Rules
**The Playlist Always Shows Rule.** Monitors give up height before the playlist loses its rows; the list keeps a 96px floor at the minimum window size.

## Elevation & Depth

Beam is flat. There are no drop shadows anywhere. Depth is conveyed by tonal alpha fills over the background, 1px hairline rules (foreground at .12) between bands, a 1px foreground-at-.20 edge on the drawer, a modal scrim behind drawer and dialogs, and 2px accent borders on floating surfaces (dropdown lists, dialogs, the Take ghost). The monitor wells read as recessed because they are true black against a themed ground.

### Named Rules
**The Outline Lifts Rule.** A surface that floats above the window gets a 2px accent border and the modal scrim, never a shadow.

## Shapes

Corners follow Hyprland: every control, well, row, popup and field uses `min(4, theme.radius)`, so Beam is square on Omarchy's default and gently rounded (never past 4px) when the desktop rounds windows. Small chips (well badges, standby thumbnail) cap at 3px. The on-air frame sits 3px outside the well with radius well + 3, so it stays concentric.

Three shapes are always round regardless of theme rounding: the Take disc (44px), the filled transport Play disc (40px), and the 8px status dots (route and tally). Slider knobs (14px) and slider tracks (4px tall, 2px radius) are round too. Toggle switches are pills only when `theme.radius > 0` and square otherwise, matching the shell's toggle.

Icons are 24-unit SVG line glyphs drawn with 1.7 stroke and round caps and joins, tinted at render time; 16px in standard icon buttons, 18px in the filled discs.

## Components

All components bind `theme.*` directly and multiply every duration by `motion` (1, or 0 when Hyprland animations are off). Press feedback is a scale to .97 over 160ms on the shell ease-out curve (`[0.23, 1, 0.32, 1]`); the two filled discs press to .92.

### Buttons
- **Shape:** control corners (`min(4, theme.radius)`), height `max(28, round(base × 2.33))`, horizontal padding `round(base × .83)`.
- **Default:** borderless and transparent at rest; hover or keyboard focus fills foreground at .08 with a 1px foreground-at-.25 outline; pressed .22; checked .18. Text in foreground; disabled text at .4.
- **Primary (`highlighted`):** solid accent fill, accent-foreground text; hover .9, pressed .82, disabled .35. One per region.
- **Bordered:** a quiet outline (foreground at .4) over a .04 fill, for secondary actions that sit alone (End projection, Add media in the playlist header, every settings action).
- **Danger (Blackout):** a bordered tool button that, when checked, fills solid red.
- **Tool size:** 26px tall at the label size, for monitor tool rows (Preview, Blackout).
- **Focus:** a 2px accent outline replaces the border.

### Icon Buttons
- **Standard:** 28px square, 16px glyph in foreground (accent when `highlighted`, e.g. the live row's play and the open Settings button), transparent at rest, .08 on hover and focus, .22 pressed. A tooltip with the accessible name appears after 400ms.
- **Take disc (`accentFill`):** 44px round accent disc with an accent-foreground arrow, captioned "Play cue" in small text below.
- **Transport Play (`filled`):** 40px round foreground disc with a background-coloured glyph.

### Inputs / Fields
- **Dropdown:** a bordered field (.04 fill, 1px foreground-at-.4 border) with a 14px chevron drawn as a 1.3px stroke that rotates 180° on open over 160ms. `quiet` drops the border and fill at rest (header routing, playback speed, preview rate) and shows them on hover.
- **Dropdown list:** a shell popup card, background fill, 2px accent border, 2px inner padding, at least 180px wide and at most 260px tall; rows fill .08 on hover and .18 when highlighted, with the current choice in accent text. It fades in from .97 scale over 180ms and out over 120ms.
- **Text field (cue start):** 26px, .04 fill and 1px foreground-at-.4 border; focus fills .08 with a 2px accent border. Right-aligned numerals.
- **Slider:** 4px track at foreground .16; fill at foreground .8, or accent for the live timeline; a 14px foreground knob that grows to 1.15 under the pointer or focus (110ms). The fill and knob glide to new values over 140ms but follow the pointer directly while dragging.
- **Toggle:** a 38 × 20 track at foreground .18 (.26 hover) with a 14px background-coloured knob; checked, the track turns accent and the knob takes the accent foreground and slides over 120ms. Label 46px from the track's leading edge.
- **Disabled:** content at .4 to .45 opacity; slider knobs hide.

### Navigation
The header is the only navigation. "Beam" in the heading size, an 8px route dot (accent on air, red on blackout, muted while projecting with nothing on air, a hollow 1px ring when output is off), two quiet routing dropdowns (output type, then display or receiver), a spacer, the projection action (primary while off, bordered while on), and the Settings and Keyboard shortcuts icon buttons. A hairline rule closes it.

### Monitor Well (signature)
A label row (tally dot, uppercase label, muted detail, trailing tools), then a true-black 16:9 well. Without a frame the well shows a centred slate: one title in the slate size and up to two lines of white-at-.72 detail, hidden below 90px of well height. When the slate's message changes it crossfades (out 90ms, in 200ms ease-out). A corner badge (cue number, or the output state) sits 8px from the top-left on the scrim, or on the accent when live. A 3px progress track runs along the well's bottom edge while media plays.

On air, a 2px accent frame fades in around the well (240ms), the label turns accent and the tally dot pulses between 1 and .35 opacity (900ms each way, in-out sine, only while animations are on). On Blackout the frame and tally turn red, a black iris disc grows from the centre over 260ms to cover the picture, and the word BLACKOUT fades in at the centre in the fixed blackout red.

### Take Ghost (signature)
When a cue or a playlist row is taken, a black card with a 2px accent border carrying the cue frame (or its title) flies from its source into the Output well over 420ms on the ease-out curve, holding .95 opacity for 300ms and fading over 160ms. Playback starts immediately; the ghost never delays it, and it is skipped entirely when animations are off.

### Playlist Rows
44px rows with control corners: number (accent when live, also the drag handle for reordering), a play icon button, title over a small muted path or status note (middle-elided), a small duration, then up, down and remove icon buttons that rest at .45 opacity until the row is hovered or cued. The cued row fills accent at .16; hover fills foreground at .06; a live row draws a 2px accent progress track along its bottom edge. A row the operator just moved stays lit in yellow at .18 for 2600ms or until it is hovered, fading back over 600ms. Rows enter by fading and sliding 16px (240ms), and displaced and moved rows glide into place (240ms). Dropping files over the list shows a 2px accent outline over an accent-at-.06 wash.

### Cards / Containers
- **Shell popup (dialogs):** centred, background fill, 2px accent border, 18px padding, over the modal scrim; enters from .97 scale and 0 opacity over 180ms ease-out and leaves over 120ms.
- **Settings drawer:** trailing-edge drawer over the modal scrim, background fill with a 1px foreground-at-.20 edge; opens over 260ms ease-out and closes over 180ms. Sections are divided by hairline rules and titled with accent section labels, with optional small muted notes; forms are two-column grids of muted field labels and full-width controls.
- **Error band:** a full-width strip of red at .10 under the header whose height opens and closes over 240ms ease-out, with red text and a Dismiss button.
- **Keycaps:** small DemiBold key names on a foreground-at-.08 chip, right-aligned in a measured column so every action starts on one line.

## Do's and Don'ts

### Do:
- **Do** bind every colour, size, corner and duration to `theme` (`theme.colors.*`, `theme.accent`, `theme.accentForeground`, `theme.fontSize`, `theme.radius`, `theme.animations`); use the frontmatter values only as fallbacks.
- **Do** express interaction state as foreground alpha: .04 rest field, .08 hover and focus, .18 selected, .22 pressed; selection as accent at .16.
- **Do** multiply every duration by the animations switch so motion is zero when Hyprland animations are off, and use the shell ease-out `[0.23, 1, 0.32, 1]` for entrances and state moves (60 to 180ms controls, 180 in and 120 out popups, 240 to 420ms state changes).
- **Do** cap corners at `min(4, theme.radius)` and keep the Take disc, Play disc, status dots and slider knobs round.
- **Do** keep monitor wells true black with white slate text and a strict 16:9 picture in every theme.
- **Do** give each region at most one solid accent action; use bordered or borderless buttons for everything else.
- **Do** mirror the layout for right-to-left languages, including knobs, indicators and popups, and leave everything that shows time running left to right.
- **Do** check a new control in the longest language at 620 × 540; `bin/test everyLanguageFits` does.

### Don't:
- **Don't** add drop shadows; floating surfaces get the 2px accent border and the scrim.
- **Don't** use red for anything but Blackout and errors.
- **Don't** light the Output well's accent frame, tally or live badge unless the audience is actually seeing media.
- **Don't** introduce a second font family or sizes outside the five-step scale.
- **Don't** let motion delay an action: Take plays at once and its ghost is decoration on top.
- **Don't** hard-code theme colours; the only fixed colours are the media-well blacks, whites, blackout red and the two scrims.
