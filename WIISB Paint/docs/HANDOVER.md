# WIISB Paint: handover (version 0.3.0)

## What you have

A working offline Windows paint program in C++20 / Qt 6.8 / CMake / MSVC x64.

* Portable build: `dist\WIISBPaint-portable\WIISBPaint.exe` (43 MB folder, plus `dist\WIISBPaint-portable.zip`).
  It was launched with a stripped PATH (Windows folders only) and started and rendered correctly, so the Qt DLLs it needs are inside the folder.
  I did not test it on a second, clean computer.
* Source, build scripts, tests, `README.md`, `docs\FORMAT.md`, `docs\M10K_CHECKLIST.md` and this file.

## Read this first: what was and was not tested

**No physical tablet was connected or used at any point. Nothing about real GAOMON M10K 2018 / AP31 behaviour has been verified.**
Pen pressure, express keys, the touch ring, the pen buttons and the driver's mapping are all untested on hardware.
Every pen result below comes from simulated input.

| What | How | Result |
|------|-----|--------|
| Core engine, layers, fill, shape-fit, file format, atomic save, corrupt-file rejection | 25 automated tests | all pass |
| Windows Ink sample decoding (pressure/1024, buttons, eraser end, phases, timestamps) | 4 tests on **hand-built** `POINTER_PEN_INFO` structures | pass |
| Input router (hover never draws, one input source per stroke, cancel, synthesized-mouse swallowing, "Waiting for pen" until evidence), shortcut conflicts, the exact M10K key layout, the ring's partial-step accumulator, M10K 2018 vs M10K Pro profile, view maths round-trips, one-undo-per-stroke | 13 more automated tests, **simulated** | pass |
| Full sticker workflow ("black cat in a yellow raincoat"): sketch at low opacity, ring-by-wheel brush size, hold-to-ellipse, E eraser toggle, inverted-pen erase, reference-marked Ink, gap-tolerant fill on a Flats layer, clipped shadow + highlight, mirror, hide sketch, typing ignores shortcuts, Space pan + focus-loss release, radial palette, save/close/reopen, recolour with alpha lock, transparent PNG export | `WIISBPaint.exe --selftest`, real Windows window, **simulated pen events** plus synthetic key/wheel/mouse events | 46 checks, 0 failed |
| Windows Ink end to end (real WM_POINTER messages) | `--ink-test` injects a synthetic pen with `InjectSyntheticPointerInput` | **inconclusive**: every injection call succeeded, the right window was under the pen, but this machine delivered zero WM_POINTER messages to it. The test reports INCONCLUSIVE and does not claim a pass. The real Windows Ink path is therefore only covered by the decoder tests above and by real use, which has not happened. |
| UI layout | screenshots at 1366x768 and 1920x1080, dark and light theme, every dialog and the radial palette, reviewed by eye | fits both sizes without cut-off panels |
| Performance | `--perf`: 3000x3000, 10 layers with content, 30 px Ribbon Ink, 600 events at 5 ms | see below |

### Performance (measured; Intel Core i5-12600K, 16 threads, Windows 11, Qt 6.8.3, Release)

Per pen event, including the recomposite and a forced repaint:

| Condition | mean | p95 | events over 16.7 ms |
|-----------|------|-----|--------------------|
| process pinned to the performance cores, high priority | 3.5 ms | 4.6 ms | 0 of 600 |
| default Windows scheduling, first run | 4.9 ms | 7.0 ms | 0 of 600 |
| default Windows scheduling, four later runs | 12.3-12.7 ms | ~17.3 ms | 34-39 of 600 (about 6%) |

The default-scheduling runs varied a lot on this hybrid CPU; the spread points at where Windows places the thread, not at a code change,
but I did not prove that further. Full-canvas redraw while panning: about 2-9 ms. Undo of a long stroke: about 35-40 ms.
On slower hardware, expect worse; I measured only this machine. These numbers are about drawing on screen; a real tablet adds its
own report rate.

## Added in 0.2.0: animation (read this too)

Frame-by-frame animation editor with a changeable frame rate, onion skin, timeline, GIF and PNG-sequence export, and a
"Save and new project" command. **Tested only with simulated input and automated checks** (13 core tests, `--anim-test` with 89 checks,
the earlier 46-check sticker session re-run and still 46/46, UI screenshots reviewed at 1366x768). Not tested: drawing animation with a real pen,
very long animations on slow computers, GIFs opened in other programs (the GIF was decoded with Qt's reader only), and animations near the
limits (2000 frames; memory for a large canvas with many frames is not capped beyond refusing absurd files on load).
Playback pre-renders each frame when the total is under about 700 MB, otherwise it composites each frame as it shows it, which may skip frames.

Decisions you may want to change: each frame owns its layers (not a shared layer set); the Paper layer is marked "carry" so new frames keep it;
the frame rate, loop and onion skin are saved with the project but are not undo steps; GIF cannot exceed 50 fps (2 hundredths of a second per frame).
"Make new projects while saving" was read as: *File > Save and new project* (Ctrl+Alt+S) plus a project name and animation option in the New Project dialog.

## Added in 0.3.0: reference pictures, tablet on/off

* `src/ui/ReferencePanel.*`: gallery panel on the side opposite the other panels, plus "Show behind the drawing". `CanvasView::drawReference` draws it
  under the artwork, or multiplies it in when the bottom layer is opaque (white paper would hide it). View only: never in the project file or an export.
  Paths are kept in the settings, not the project, so a project sent to someone else has no reference picture.
* First start asks whether a pen tablet is used. `TabletConfig::setUsesTablet` switches between mouse-only and the earlier pen setting; it is also in
  the Settings menu and the tablet window. People updating from an earlier version are asked once too.
* `--ref-test <dir>` runs 26 checks. Each scripted mode now has its own test settings folder, so the modes can run side by side.
  Still no physical tablet: that the switch turns a real pen off and on again is untested.

## Added in 0.5.0: video import and sound in animations

* `src/ui/Media.*` reads video and audio with Media Foundation; `src/ui/VideoImport.*` is the dialog and the limits;
  `src/core/Sound.*` is the clip model and mixer; `src/ui/SoundPlayer.*` plays it (waveOut); `VideoWriter` exports MP4 with AAC.
* Every clip is converted to 48 kHz stereo and stored in the project (`SNDS`/`SNDD` chunks, FORMAT.md). Older app versions
  open such a project without its sound, and drop it if they save.
* A sound starts on a frame: inserting or deleting frames before it carries it along; re-ordering frames does not.
* Save and load run on the window's thread: about 2 s each for a 200 MB video project on the dev machine.
* Tested with video and audio files made by the tests. **Not tested:** files from phones, cameras or other programs, HEVC, MKV, WebM,
  Bluetooth speakers (picture/sound delay), and listening to the result.

## Start menu (added after 0.2.0's animation work)

An animated start menu (`src/ui/StartScreen.*`): intro stagger, hover lift, self-painting brush ribbons, slide-up exit. `--start-test <dir>` runs 42
checks, at 1366x768 and at this machine's full screen: background about 62 fps with under 3 ms of painting per frame, exit 16 frames in 0.24 s.
Those figures are from this PC only (i5-12600K, 150% scale). Not tested: a real pen tapping the menu (the pen routing check is simulated),
slower machines, multiple monitors, and how it feels to use. Scripted runs (`--selftest`, `--anim-test`, ...) now use Qt's test settings folder, so
they no longer add files to your real recent list.

## What is implemented

Drawing: one stroke engine (distance-based resampling, separate pressure smoothing, stabiliser 0 = raw), ten brush presets, brush
editor, pressure curves, shape correction after about 450 ms, reference fill with gap closing, eyedropper, hold-Alt quick colour,
smudge/blender, rectangle / ellipse / lasso / colour-range selections, lasso fill, feather, copy / cut / paste-as-layer, numeric transform.
Layers: folders, masks, clipping, alpha lock, lock, solo, reference, Normal / Multiply / Screen / Overlay / Add, opacity, drag reorder.
View: pan, zoom, fit, 100%, rotate, mirror, canvas-only (Tab), reference-image window.
Files: versioned `.wpaint` (FORMAT.md), atomic save, PNG/JPEG import and export, recovery snapshots every 45 s, close prompts.
UI: charcoal/graphite theme with one mint accent, light theme, interface scaling, three workspaces, left-handed mirror, radial palette
(8 slots + centre colour control), rebindable shortcuts with conflict refusal.
Tablet: profile vs observed API, scratch pad, curves (Linear default), Try My Stroke, no-pressure checklist, screen-ratio help, key guide,
exe path + Copy path, touch-ring teaching with accumulated wheel steps and a size HUD. Hold modes release on focus loss.
The driver files are never touched and no vendor SDK is needed.

## What is missing or limited (exact list)

1. **WinTab is not implemented.** The pen path is Windows Ink (WM_POINTER) first, Qt tablet events as the fallback, and the status bar
   names whichever was actually seen. If your driver only gives pressure through WinTab, pressure will not work until WinTab is added.
2. Transform is a numeric dialog (Ctrl+T) with live preview; there are no on-canvas handles.
3. There is no Hand tool button (Space-pan covers it), and no snapping, symmetry or straight-line guide tools.
4. No OpenRaster/PSD export; no per-layer effects beyond the five blend modes.
5. Milestone 4 (comic tools, paint mixing, time-lapse) is roadmap only and has no UI. Animation is basic (see above).
6. The ring and key behaviour depends on what the GAOMON driver sends; the *Touch ring* tab teaches it by capture rather than assuming.
7. The perf spread above is unexplained beyond the scheduling observation.
8. Not tested: a second clean PC, high-DPI monitors other than this 150% one, multiple monitors, very large canvases near the 100 MP limit,
   unusual pens, Windows 10.

## Next steps for you

1. Do `docs\M10K_CHECKLIST.md` with the real tablet. The first lines (driver, Windows Ink, "Observed" API, pressure) decide whether
   pressure works; send me the observed API and raw-pressure line from *Settings > Tablet > Device* if anything is off.
2. If pressure is flat, try the *No pressure?* tab first; if it is still flat with Windows Ink on, WinTab is the next piece of work.
3. Run `scripts\test.ps1` and `WIISBPaint.exe --selftest <folder>` after any change.

## Developer notes

* Build: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1`; tests `scripts\test.ps1`; package `scripts\package.ps1`.
* The UI is a static library (`wpui`) shared by the app and the tests; core is `wpcore`, input is `wpinput`.
* `build.ps1` touches `CMakeLists.txt` on each run so Qt's moc notices new headers.
* `.toolchain\` (Qt, about 1 GB), `build\`, `dist\` and `.scratch\` are git-ignored. Nothing has been committed.
