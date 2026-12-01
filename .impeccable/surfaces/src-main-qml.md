---
version: 1
slug: "src-main-qml"
primary_target: "src/Main.qml"
related_targets: []
---

Scope: Beam's single controller window (Main.qml and its components, settings drawer, dialogs). Mode: Operate.

Audience/task: an Omarchy operator running a screening — choose an output, prepare a private cue, take it to the audience, ride transport, recover from blackout/standby. Constraints: every existing capability, shortcut, accessible name and objectName survives; full live palette, base-size type, Hyprland rounding and Hyprland animations toggle are followed live.

Chosen direction: Preview / Program monitors in the Omarchy 4.6 kit. Memorable moment: Take — the cue moves into Program.

## Direction contract

THESIS: Cue and audience are two monitors side by side, and Take moves one into the other. Refuses the stacked-form controller (header, combos, boxed list, transport) that every pre-4.6 Beam and most players ship.

OWN-WORLD: Omarchy 4.6 shell kit on the live theme: borderless controls with alpha state fills (0.04/0.08/0.22, accent 0.16–0.18 selection), one rule under the header, small uppercase accent section labels, black 16:9 monitor wells, accent outline only on the Program well while on air, red only for BLACKOUT/errors, monospace at the shell type scale, theme.radius corners capped at 4.

STORY: The operator sees at a glance what the audience sees and what is queued, believes nothing reaches the screen until Take, and works the rest from the playlist and keyboard.

FIRST VIEWPORT: 48px header: Beam, output route chip with state dot, Blackout, End/Start projection, Settings, help. Below, two equal monitors (Preview left with start scrubber, Program right with ON AIR / STANDBY / BLACKOUT slate and progress) with a round accent Take button between. Transport row with timeline and volume. Playlist fills the rest with Open/Save/Add, rows with number, state glyph, title/path, duration, row actions; toggles footer.

FORM: Preview/Program monitors, position 4 on my ordered list of 7. seed:177694d9c13e4600. Signature interaction: Take slides a ghost of the Preview frame into Program (ease-out 0.23,1,0.32,1, ~420ms) while Program's state slate crossfades; Blackout irises Program to black. Motion grammar: shell durations (60–180ms controls, 180/120 popups, 240–420 state), all via duration() that returns 0 when Hyprland animations are off; reordered rows move in place and a changed row stays lit until noticed.

FINISH: unreviewed and undocumented is unfinished; this build ends with the finish review, the verdict, DESIGN.md, and every shipping raster carrying its provenance
