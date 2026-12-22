# GAOMON M10K 2018 (AP31 pen): manual test checklist

**Nothing on this list has been run by the developer.** No physical tablet was available while WIISB Paint was built; all
automated tests use simulated input. Tick these boxes yourself, note the result, and treat any failure as a bug to report.

Device: GAOMON M10K 2018, AP31 pen. Screenless, 10 x 6.25 in, 8192 advertised pressure levels, 10 express keys, touch ring,
round function key, two pen buttons, no tilt. (This is **not** the M10K Pro.)

Test date: ____________   Driver version: ____________   Windows version: ____________   Monitor(s): ____________

## A. Driver preparation (outside the app)

- [ ] Install the current GAOMON driver for the M10K 2018 and restart if it asks.
- [ ] In the driver, keep **Windows Ink** enabled (needed for pressure in this app). If a "Use Windows Ink" box exists, tick it.
- [ ] Map the pen to the monitor you will draw on and check the working area matches the screen's proportions (no stretching).
- [ ] Optional: add `WIISBPaint.exe` as an application profile (Settings > Tablet > Device shows the path with a **Copy path** button).
- [ ] Program the express keys to send the shortcuts shown in Settings > Tablet > Express keys:
  Key 1 `Ctrl+Z` | Key 2 `Ctrl+Shift+Z` | Key 3 `B` | Key 4 `I` | Key 5 `Space` | Key 6 `M` | Key 7 `G` | Key 8 `L` | Key 9 `Ctrl+Shift+N` | Key 10 `Ctrl+S`
  Upper pen button: right-click (or `Q`) | Lower pen button: `E`. Leave the round function key in the driver.

## B. First detection (Settings > Tablet > Device)

- [ ] Before touching the pen, "Observed" shows **Waiting for pen input**, and the profile says GAOMON M10K 2018.
- [ ] Hover the pen over the tablet: it changes to "Windows Ink (WM_POINTER)" (or, if it falls back, "Qt tablet events"). Write which: ________
- [ ] Touch down on the scratch pad: "Pressure data: yes". After a hard and a light stroke it says "varies with pressure".
- [ ] Note "Raw pressure seen: last N of max M" (expected max 1024 under Windows Ink; this is the API range, not the 8192 levels).
- [ ] Hover shows no ink; the cursor outline follows the pen tip without lag or offset.

## C. Pressure feel (Scratch pad & curve, Try My Stroke)

- [ ] A very light touch makes a thin/faint stroke; a firm press makes a thick/dark one; there is no sudden jump in the middle.
- [ ] Soft / Linear / Firm visibly change the response. Linear is the default.
- [ ] "Try My Stroke" replays your stroke under each curve side by side; pick the one that feels right and press OK.
- [ ] A slow, steady diagonal line is smooth (no stair-steps) with Stabiliser 0, and smoother with Stabiliser raised.
- [ ] If pressure does not work, the "No pressure?" tab's checklist leads to a fix (record what was needed): ________

## D. Mapping (Screen ratio tab)

- [ ] The circle test draws a circle, not an oval. The corner test reaches all four screen corners and edges.
- [ ] Left-handed mode mirrors the panels and the key-guide order; turning it off restores them.

## E. Express keys and buttons

- [ ] Keys 1-10 each do the action in the table (check Undo, Redo, Brush, Eyedrop-once, pan while held, mirror, fill, lasso, new layer, save).
- [ ] Key 5 (`Space`) pans only while held and stops when released. Switching to another window while it is held does not leave pan stuck.
- [ ] Upper pen button opens the radial palette; releasing over a wedge picks it; the centre cancels; `Esc` dismisses.
- [ ] Lower pen button toggles the eraser and pressing again returns to the previous brush.
- [ ] Typing a layer name or a hex colour does **not** trigger tool shortcuts.
- [ ] Flipping the pen to its eraser end (if your pen has one) erases without changing the selected tool. (The AP31 may not have an eraser end; note: ________)

## F. Touch ring (Settings > Tablet > Touch ring)

- [ ] Pick a ring mode, press **Teach clockwise**, turn the ring one notch clockwise; then **Teach anticlockwise** and turn it back. Note whether the driver sends **keys** or **wheel events**: ________
- [ ] After teaching, the ring changes brush size, with a HUD such as "Brush 24 px"; a slow turn still moves in whole steps (partial wheel steps accumulate).
- [ ] The round function key switches the ring's function in the driver. If you map other ring modes (zoom, rotate, opacity), they work.

## G. The acceptance drawing: a black cat in a yellow raincoat sticker, with almost no keyboard

- [ ] New document; loose blue pencil sketch at reduced opacity (Blue Draft).
- [ ] New layer "Ink", tapered line with Ribbon Ink; ring adjusts the brush size while drawing.
- [ ] Pen button erases a mistake.
- [ ] Draw a wobbly circle and hold the pen still ~0.5 s: it becomes a clean ellipse.
- [ ] Mark Ink as the fill boundary (Ref). Fill on a separate "Flats" layer: colour reaches the lines, does not leak through the tiny gap.
- [ ] Clipped purple shadow layer and a white highlight layer.
- [ ] Mirror the view (`M` / Key 6), hide the sketch layer.
- [ ] Save (`.wpaint`), close, reopen: layers, opacity, clipping, blend modes are intact.
- [ ] Recolour the coat (Alpha lock on its layer, then paint).
- [ ] Export a transparent PNG; open it in another viewer and confirm the background is transparent and the edges are clean.

## H. Robustness

- [ ] Unplug/replug or sleep the tablet mid-session; the app does not freeze, and the status bar recovers on the next hover.
- [ ] End the app with Task Manager while a document is dirty; on the next start the recovery prompt appears and restores it.
- [ ] 1366x768 and 1920x1080 displays: nothing is cut off; scale the interface (View > Interface size) if text is small.

## Reporting

For every failed line, write down the line, what you did, what happened, the **observed** API shown in Settings > Tablet > Device,
and the driver version. Pressure problems with Windows Ink disabled in the driver are expected; WinTab is not implemented.
