# WIISB Paint

An offline Windows drawing and painting app, built for pen tablets and tuned for the **GAOMON M10K 2018 (AP31 pen)**.
No account, no ads, no subscription, no cloud. It is one `.exe` (plus the Qt DLLs beside it).

> **Honest status.** The drawing, layers, fill, saving and tablet-settings features are implemented and are covered by automated
> tests that use *simulated* pen input. **It has not been used with a physical tablet.** The physical checks are in
> [docs/M10K_CHECKLIST.md](docs/M10K_CHECKLIST.md); until you tick them, treat pen pressure and the express-key/ring workflow
> as untested on real hardware. See [Tested and untested](#tested-and-untested).

## Video and sound in animations (0.5.0)

* **Import video** (*Animation* or *File* menu, or the timeline). Pick the part you want, the frames per second and the size.
  It becomes a new animation, or goes into the open one after the current frame. Each frame's picture sits on a **Video** layer
  with an empty layer above it to draw on; onion skin leaves the video layer out. The video's sound can come with it.
* **Add sound** puts an audio file (or a video's sound) on the timeline, starting on the current frame. Drag its bar to move it;
  right-click for volume, "add blank frames until this sound ends" and remove. Sounds are saved inside the project.
* **Export** as **Video (MP4)** to keep the sound. A GIF cannot hold sound.

Video frames are pictures held in memory, so long or large videos are limited (2000 frames; at most 2 GB, or a quarter of
this PC's memory). A 10 s clip at 12 fps and 1280 x 720 takes about 450 MB of memory and saves as roughly 200 MB.
Which formats open depends on the codecs Windows has: MP4, MOV, WMV, AVI, MP3, WAV and M4A are the usual ones.

## Recording and text (0.4.0)

* New pictures and animations are **recorded as you make them**: the artwork, layers, reference pictures and animation
  frames. Use the **Recording** menu to watch it, save it as an MP4, pause it, or turn automatic recording off.
  Recordings stay on your PC.
* **Text tool** (T): click the picture and type. Each piece of text gets its own layer.

## Run it

Portable build (no install): run `dist\WIISBPaint-portable\WIISBPaint.exe` (create it with the package step below).
A development build is at `build\Release\bin\WIISBPaint.exe`.

On first start the app asks **Do you draw with a pen tablet?** Answer *No, I use a mouse* and pen input is switched off; answer
*Yes, set it up* and the tablet window opens at the scratch pad so you can check pen pressure. Change it at any time with
**Settings > Use a pen tablet**, or in **Settings > Tablet setup...**.

## Build, test, package (PowerShell)

Requirements: Windows 10/11 x64, Visual Studio 2022 Build Tools (MSVC, Windows SDK, bundled CMake and Ninja), Qt 6.8 `msvc2022_64`.
If you have no Qt, `scripts\setup-toolchain.ps1` downloads one into `.toolchain\` (needs Python and an internet connection once).
To use your own Qt, set `WIISB_QT` to its `msvc2022_64` folder.

Run these from the project folder. `-ExecutionPolicy Bypass` is needed because Windows blocks unsigned local scripts by default.

```powershell
# one-time (only if Qt is not installed)
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\setup-toolchain.ps1

# build app + tests (Release) -> build\Release\bin\WIISBPaint.exe, wiisb_tests.exe
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1

# automated unit/integration tests (headless, simulated input)
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test.ps1

# portable folder + zip -> dist\WIISBPaint-portable\ and dist\WIISBPaint-portable.zip
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package.ps1
```

Command-line options of `WIISBPaint.exe` (mostly for verification):

| Option | What it does |
|--------|--------------|
| `file.wpaint` or an image | open it (images are imported as a new document; the original is never overwritten) |
| `--selftest <dir>` | runs the scripted "black cat in a yellow raincoat" sticker session with **simulated** pen input; writes screenshots, a `.wpaint`, a PNG and `selftest_report.txt` |
| `--ink-test <dir>` | tries to inject a **synthetic** Windows Ink pen and check the WM_POINTER path (see status below) |
| `--ref-test <dir>` | checks reference pictures and the tablet on/off choice |
| `--perf <dir>` | stroke-latency measurement on a 3000 x 3000, 10-layer document; prints hardware and timings |
| `--dialog-shots <dir>` | renders every dialog and the radial palette to PNGs |
| `--screenshot <png> --size WxH` | start-up screenshot at a given window size |
| `--write-icon <path>` | writes the application icon |
| `--no-recovery-prompt` | skip the "restore unsaved work" question at start |

## Changing the name, icon or theme

* Name, organisation, exe name, version and file extension are macros in `src/ui/AppInfo.h`; the Windows resource strings are in `resources/app.rc`.
* Colours and spacing are in `src/ui/Theme.cpp` (dark and light themes, UI scale). Icons are drawn in code in `src/ui/Icons.cpp`.
* The icon file is `resources/app.ico`; regenerate it with `WIISBPaint.exe --write-icon resources\app.ico`.

## Using it

Layout: menus and document tabs on top, a context strip for the current tool, a slim tool strip on the left (with draggable
**Size** and **Opacity** sliders), colour wheel / brushes / layers on the right, status bar below. **Tab** toggles canvas-only mode.
Workspaces (Sketch, Colour, Minimal), *Light theme* and *Interface size* are under *View*. The left-handed workspace switch is in *Settings > Tablet setup > Device*. Tap-to-toggle alternatives for Space and Q (for key layouts that cannot hold a key) are in the *Settings* menu.

**Start menu.** Opens when the app starts with nothing to restore or open, when you close the last tab, and from *File > Start menu*. From it:
new picture, new animation, open, "just draw", five quick sizes and your recent projects with thumbnails. It animates in and lifts away when you
pick something. `Esc` closes it, arrows/`Tab` + `Enter` drive it from the keyboard, and the tick box at the bottom turns it off at start-up.
If Windows *Animation effects* is off, it appears without movement. The pen cannot draw on the canvas underneath while it is up.

**Reference pictures.** *File > Add reference pictures...* or *View > Reference* opens a panel beside the canvas. Add several pictures (button,
paste, or drop files on the panel), click one to look at it, drag and wheel to move and zoom, `Alt`+click to pick a colour from it, or *Pop out* for a
floating window. Tick **Show behind the drawing** to put the picture in the background of the canvas for tracing, with a *Strength* slider. It shows on
transparent canvases and on white paper. It is only a guide: it is never saved into the picture or exported. The panel remembers your pictures, and
each saved project remembers its background picture, by file location (moved or deleted files are left out).

Core keys (all rebindable in *Settings > Keyboard shortcuts*; typing in a text box never triggers them):

| Key | Action | Key | Action |
|-----|--------|-----|--------|
| `B` | paint brush | `E` | toggle eraser (restores previous brush) |
| `I` | pick colour once, then back | `Alt` (hold) | quick colour sampling |
| `G` | fill with reference | `L` / `Shift+L` | lasso / lasso fill |
| `U` / `Shift+U` / `W` | rect / ellipse / colour-range selection | `S` | smudge |
| `Space` (hold) | pan | `R` (hold) | rotate view |
| `0` / `1` / `Shift+R` | fit / actual pixels / reset rotation | `M` | mirror view |
| `[` `]` | brush size | `X` | swap colours |
| `Q` | radial palette (tap, or hold and release over a wedge; centre cancels; `Esc` dismisses) | `Tab` | canvas-only |
| `Ctrl+Z`, `Ctrl+Shift+Z` | undo, redo | `Ctrl+T` | numeric transform |
| `Ctrl+Shift+N` | new layer | `Ctrl+J` / `Ctrl+E` | duplicate / merge down |
| `/` | alpha lock | `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+Shift+E` | save, save as, export PNG/JPEG |

Layer features: paint layers, folders, masks, clipping, alpha lock, lock, solo, reference ("use as fill boundary"), blend modes
(Normal, Multiply, Screen, Overlay, Add), opacity. Brushes: ten presets (Blue Draft, Graphite HB, Broad Graphite, Ribbon Ink,
Fineliner, Flat Marker, Soft Airbrush, Dry Paint, Pixel, Blender), all from one engine; edit, duplicate, import/export your own.
Stabiliser 0 is raw input. Holding a stroke still for about 450 ms turns a wobbly circle/line into a clean ellipse/line.

Animation (*Animation* menu, or *Animation* when making a new project): turn any project into a flip-book. A timeline panel appears at the bottom with
frame thumbnails (click to go to a frame, drag to re-order, right-click for Duplicate/Delete), play/pause, a **Speed** box (1-120 fps, changeable at
any time and saved with the project), Loop and Onion skin (previous frame red, next frame green). Each frame is a full set of layers; a layer marked
"Keep the selected layer in every new frame" (the Paper layer is marked automatically) is copied into each new blank frame. Playback follows the clock,
so it lasts frames / fps seconds even if the computer is slow (frames are skipped, and it says so). Touching the canvas with the pen stops playback.
Export a video (MP4, with sound), an animated GIF (shared 256-colour palette; a GIF cannot play faster than 50 fps) or a numbered PNG sequence. All frame and sound edits are undoable.

| Key | Action | Key | Action |
|-----|--------|-----|--------|
| `P` | play / pause | `,` / `.` | previous / next frame |
| `N` / `Shift+N` | new blank frame / duplicate frame | `Ctrl+Alt+S` | **Save and new project** |

*File > Save and new project...* saves the current project (asking for a file name if it has none; cancel and nothing new is started), then opens
the New Project dialog, which now takes a project name and an Animation checkbox with the frame rate.

Files: the project format is `.wpaint` (see [docs/FORMAT.md](docs/FORMAT.md)): versioned, checksummed, saved atomically.
PNG (transparent) and JPEG export never change the project. Unsaved work is snapshotted every 45 s and offered back after a crash.

## Tablet setup (GAOMON M10K 2018)

Open **Settings > Tablet setup...**. It shows the profile you chose separately from what the app actually observed
("Waiting for pen input" until a pen is seen), a scratch pad with live pressure, Soft/Linear/Firm/Custom curves
(starts Linear), "Try My Stroke" replay, a no-pressure checklist, Monitor/Screen Ratio help with circle and corner tests,
a left-handed mode, the suggested express-key layout, the `WIISBPaint.exe` path with a **Copy path** button, and touch-ring teaching.
The app never edits driver files and needs no vendor SDK. Program the keys in the GAOMON driver to send the shortcuts shown in the
*Express keys* tab. Full physical test list: [docs/M10K_CHECKLIST.md](docs/M10K_CHECKLIST.md).

## Tested and untested

| Area | How it was checked | Result |
|------|--------------------|--------|
| Core (tiles, undo, layers, blends, fill, shape fit, file format, atomic save, corrupt-file rejection) | `wiisb_tests.exe`, 25 tests | pass |
| Input decoding (Windows Ink pressure/buttons/phases from fabricated structures), router rules, shortcuts, ring accumulation, M10K profile, view maths, stroke + undo | `wiisb_tests.exe`, 17 tests (**simulated**) | pass |
| Animation workflow, 89 checks: new animated project, drawing 6 frames with a simulated pen, N / Shift+N / , / . / P keys, frame rate box (12, 6, 120 limit), timed playback at 10 fps, pen-touch stops playback, onion skin, delete/duplicate/drag-reorder with undo, save/close/reopen, Save and new project, GIF decoded by Qt and PNG sequence, still to animation and back | `WIISBPaint.exe --anim-test <dir>`, **simulated** pen, real widgets | pass |
| Animation core: timeline operations, undo across frames, v2 file round trip, corrupt/truncated v2 files, exact GIF delays and LZW (decoded by Qt's GIF reader), transparency, PNG sequence | `wiisb_tests.exe`, 13 `anim_*`/`gif_*` tests | pass |
| Start menu, 42 checks: intro, hover and exit animation, frame timing at 1366x768 and full screen, pen and shortcut blocking, every card, recent projects, the start-up switch, small window, light theme, animations off | `WIISBPaint.exe --start-test <dir>`, simulated pen/mouse/keys | pass |
| Video and sound: mixing, timing, undo, saving, damaged files; MP4 written and read back (colours and tone at the right times, sideways phone-style video, odd and large canvases); WAV conversion; playback position on this PC's sound device | `wiisb_tests.exe`, 15 `sound_*`/`media_*`/`video_*`/`surface_*` tests, **files made by the tests themselves** | pass |
| Video import and sound through the real window: import, add, drag a bar, play and loop, save, reopen, export, close while playing | `WIISBPaint.exe --anim-test`, simulated mouse | pass |
| Video from a phone, camera or other program; hearing the sound by ear | **not done** | **untested** |
| Reference pictures and the tablet question/switch, 26 checks: gallery, background on a transparent canvas and on white paper, not in the exported PNG, remembered per project, first-start answers, Settings switch | `WIISBPaint.exe --ref-test <dir>`, simulated | pass |
| Whole sticker workflow, 46 checks | `WIISBPaint.exe --selftest` on the real Windows platform, **simulated** pen events and synthetic key/wheel/mouse events | pass |
| UI at 1366x768 and 1920x1080, dark and light | screenshots reviewed by eye | fits, readable |
| Performance (3000x3000, 10 layers, 30 px ink) | `--perf` | see docs/HANDOVER.md |
| Windows Ink end to end via an injected synthetic pen | `--ink-test` | **inconclusive**: injection succeeds but this machine delivered no WM_POINTER messages to the window; reported as inconclusive, not as pass |
| **A physical GAOMON M10K 2018 / AP31 pen** | **not done** | **untested** |
| WinTab driver API | not implemented | missing (Windows Ink first, Qt tablet events as fallback) |

## Not included yet

On-canvas transform handles (a numeric Transform dialog exists), snapping/symmetry/straight-line guides, WinTab,
OpenRaster/PSD, and Milestone 4 extensions (comic panels and speech bubbles, richer paint mixing, time-lapse) are
roadmap only. Animation is a basic frame-by-frame editor: no per-frame timing (one speed for the whole project), no tweening,
and sounds cannot be trimmed or faded. Their controls are deliberately not in the UI.

## Project layout

```
src/core    pixel storage, brushes, stroke engine, fill, shape correction, layers, undo, file format (no UI)
src/input   pointer normalisation, Windows Ink path, input router, tablet profiles, shortcut map
src/ui      Qt widgets: main window, canvas, panels, dialogs, self-tests
tests       unit + integration tests (wiisb_tests)
scripts     build / test / package / toolchain
docs        FORMAT.md, M10K_CHECKLIST.md, HANDOVER.md
```
