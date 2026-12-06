# v0.8.8 - eight palettes, one colour model

**0.8.8 is 0.8.7b plus a colour pass over the whole product.** Every shipped theme is
rebuilt on one model, the two that are compiled into the binary (Obsidian and Light)
are rebuilt inside it, and two are new: Matisse and Morandi. It also carries
everything 0.8.7b shipped - the notification-area icon and the per-session sampler
back at 0.8.4, and the frame loop on a fixed 30 fps.

## The model

The old palettes were a pile of hex values: five dark themes built from pure neon
(`#00FFCC`, `#FFEE00`, `#FF0022`) on near-black, one pale green theme, and no rule
connecting them. What the app actually reads is a handful of fields, and everything
else is derived:

- **`windowBg` is the ground.** The studio derives its panel surfaces from it (about
  94.5% of it), so this one value decides half the screen.
- **`phaseStreaming` is the single global accent.** Selection is
  `mix(windowBg, accent, 22%)`; the CPU bar, the focus ring, the checkbox and the
  scrollbar hover all come from it too.
- **`todoDone` is success, `statusError` is danger, `textDisabled` is the muted ink**
  (clamped by `readable()` so it cannot fall below the floor).
- **A value ladder keeps the layers apart.** Light themes run 97 / 95 / 88 / 77 / 64 /
  57%, dark ones 0.2 / 0.6 / 1.2 / 2%, and the border always sits one step below the
  surface it outlines.

Every palette now decides those first, then fills the remaining fields in the same
family. The result is that two themes can be equally "balanced" without looking alike.

## The eight

| Theme | Identity | Ground | Accent |
|---|---|---|---|
| Matisse | warm paper + Fauvist inks | `#F7F1E6` | cobalt `#1D3FAE` |
| Morandi | cool grey shell + ivory | `#DEDCD4` | dusty blue `#3F7591` |
| Artism | dark umber gallery | `#171310` | sienna `#C9713F` |
| Colorblind Safe | Okabe-Ito on neutral light | `#F4F4F0` | blue `#0072B2` |
| Forest | light woodland | `#EDF0E7` | moss `#3F6B3A` |
| Monochrome Dark | strict greyscale | `#121212` | grey `#C8C8C8` |
| Cyber Punk | near-black + neon triad | `#05060A` | cyan `#00F0FF` |
| Vibrant Focus | white + electric | `#FFFDF6` | blue `#1B4DFF` |

## What changed per theme

- **Cyber Punk** is now the Cyberpunk 2077 triad: chrome yellow `#FCEE0A`, neon cyan
  `#00F0FF`, electric crimson `#FF003C` on `#05060A`, with mint `#2BE38A` for success
  and magenta `#FF2BD6` for emphasis. The previous version was cyan on black.
- **Colorblind Safe** now really is Okabe-Ito (`#0072B2`, `#00956D`, `#B24E00`,
  `#8C6A00`, `#CC79A7`...) on a neutral light ground. It used to be a dark theme with
  an orange/blue pair that had nothing to do with the name.
- **Artism, Forest, Vibrant Focus** were rebuilt around their own ladders; Forest is
  still the light one, Artism still the dark warm one, Vibrant still the loud one.
- **Monochrome Dark** stays strictly without hue and separates "ok" from "failed" by
  value, which is what a greyscale theme can honestly do.
- **New:** Matisse (the one this pass was designed from) and Morandi.

## Obsidian and Light are code, which is why Obsidian looked untouched

`ThemeColors::obsidian()` and `ThemeColors::light()` are compiled into the binary
(`src/tui/theme_colors.cpp`), not files in `projv_files/theme/`. A pass that only
rewrites theme JSON cannot reach them. Both were rewritten field by field - 74 values
each, generated in `PROJV_THEME_FIELDS` order rather than typed by hand - and
rebuilt:

- **Obsidian** is now amethyst glass: ground `#0E0F14`, panels `#1B1D26`, accent
  `#8B7BFF`, success `#4FC7A8`, danger `#E0576E`.
- **Light** is warm paper with a deep indigo accent: ground `#FAF8F4`, panels
  `#F6F3EC`, accent `#2F3E9E`, success `#1B7A5A`, danger `#B03028`.

## Where the themes live

The eight files are `projv_files/theme/*.json` in the repository, and the release
package copies that whole directory (`install(DIRECTORY projv_files/ ...)` in
`CMakeLists.txt`), so the zip and the tarball ship every one of them. Obsidian and
Light ship inside the binary, as they always have.

## Checks

Every file: 74 fields, no missing or extra keys, every value `#RRGGBB`, and every
ink-on-surface pair at or above its floor - body text at least 10:1, secondary text
at least 3.6:1, accents at least 3.5:1. Each theme was then rendered through the real
draw path (`--screenshot`, hidden window, demo chat) and looked at, eight at a time on
one contact sheet. That is how a theme that had silently fallen back to the built-in
dark palette was caught.

## Tests

`proJV_tests`: 635 cases, all green. `ctest`: 2/2 (`proJV_tests`, `studio_copy_probe`),
Windows, MSVC 2019, clean Release build.

## One more thing

I don't like NVIDIA.
