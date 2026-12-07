# Project Agent Guidelines

## Build (Windows)

- Build with MSYS2 `clang64` (`clang++`, CMake, Ninja, Qt 6) and `ffmpeg` / `ffprobe` on `PATH`.
- Close any running `omacut.exe` before relinking, since Windows locks the active binary.

## Code Comments

- Do not add unnecessary comments.
- Comment only when the code is not self-explanatory: the why, a non-obvious constraint, or a platform workaround.
- Never add comments that restate the code, narrate changes, or label obvious sections.

## UX and Behavior Preferences

- Prefer lossless, low-CPU operations by default when no re-encoding is needed, with automatic fallback when re-encoding is required.
- Put export configuration in an in-app dialog rather than crowding OS file pickers.
- Keep destructive-action warnings generic (do not interpolate filenames) and display them in red.
- Keep preview/playback controls (such as volume and mute) strictly preview-only; never let them alter exported output, and do not let them steal keyboard focus from editing hotkeys.

## Tests and Translations

- Do not pass new strings to `tr()` or `qsTr()` unless they are added to `src/i18n/en.json` and every locale catalog.
- Keep test stubs in sync with the real backend's QML-exposed API.
- Keep QML free of runtime warnings.
