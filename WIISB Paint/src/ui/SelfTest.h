// Scripted acceptance session driven by SIMULATED pointer input (never a physical tablet).
#pragma once
#include <QString>

namespace wp {
class MainWindow;
// Runs the little-black-cat-in-a-yellow-raincoat sticker session through the real canvas/router code path,
// writes screenshots + the saved project + the exported PNG into `outDir`, prints a PASS/FAIL report and returns the exit code.
int runSelfTest(MainWindow& win, const QString& outDir);
// Renders every dialog and the radial palette to PNGs in `outDir` for visual review (no input simulated).
int runDialogShots(MainWindow& win, const QString& outDir);
// Measures stroke latency on a 3000x3000 document with 10 layers and prints hardware + timings.
int runPerf(MainWindow& win, const QString& outDir);
// Scripted animation session (simulated pen + real widgets): frames, fps, playback timing, onion skin, undo, save/reopen,
// "save and new project", GIF/PNG export. Results go to <dir>/animtest_report.txt; returns the number of failed checks.
int runAnimTest(MainWindow& win, const QString& outDir);
// Scripted start-menu session: intro animation, hover, pen blocking, keyboard, cards, recent files, the startup switch.
// Results go to <dir>/starttest_report.txt; returns the number of failed checks.
int runStartTest(MainWindow& win, const QString& outDir);
// Windows Ink (WM_POINTER) decoding test using a synthetic pen device. Not a physical-tablet test.
int runInkInjectTest(MainWindow& win, const QString& outDir);
// Reference pictures (gallery, behind the drawing, never exported) and the tablet on/off choice.
int runReferenceTest(MainWindow& win, const QString& outDir);
// Process recording (strokes, frames, reference pictures, text) and the MP4 made from it.
int runRecordTest(MainWindow& win, const QString& outDir);
}
