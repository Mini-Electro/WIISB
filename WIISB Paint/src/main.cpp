#include "input/InputRouter.h"
#include "input/WinPointer.h"
#include "ui/AppInfo.h"
#include "ui/AppState.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/SelfTest.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QStandardPaths>
#include <QTimer>

int main(int argc, char** argv) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QApplication::setApplicationName(WP_APP_NAME);
    QApplication::setOrganizationName(WP_APP_ORG);
    QApplication::setApplicationVersion(WP_APP_VERSION);
    app.setWindowIcon(wp::appIcon());

    QCommandLineParser cli;
    cli.setApplicationDescription("WIISB Paint - offline drawing for pen tablets");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption writeIcon("write-icon", "Write the application .ico and exit.", "path");
    QCommandLineOption selftest("selftest", "Run the scripted sticker session with simulated pen input, save results to <dir>, and exit.", "dir");
    QCommandLineOption inktest("ink-test", "Inject a SYNTHETIC Windows Ink pen stroke and verify the WM_POINTER path; results go to <dir>.", "dir");
    QCommandLineOption dshots("dialog-shots", "Render every dialog and the radial palette to PNGs in <dir> and exit.", "dir");
    QCommandLineOption animtest("anim-test", "Run the scripted animation session (simulated pen) and save results to <dir>.", "dir");
    QCommandLineOption starttest("start-test", "Run the scripted start-menu session and save results to <dir>.", "dir");
    QCommandLineOption reftest("ref-test", "Check reference pictures and the tablet on/off choice, save results to <dir>, and exit.", "dir");
    QCommandLineOption rectest("record-test", "Check the process recording and the text tool, save results to <dir>, and exit.", "dir");
    QCommandLineOption perf("perf", "Measure stroke latency on a 3000x3000, 10-layer document; report goes to <dir>.", "dir");
    QCommandLineOption shot("screenshot", "Save a screenshot of the main window after start-up and exit.", "png");
    QCommandLineOption size("size", "Window size for --screenshot / --selftest, e.g. 1366x768.", "WxH", "1500x900");
    QCommandLineOption noRecover("no-recovery-prompt", "Do not offer to restore unsaved documents at start-up.");
    cli.addOption(writeIcon);
    cli.addOption(selftest);
    cli.addOption(shot);
    cli.addOption(inktest);
    cli.addOption(perf);
    cli.addOption(animtest);
    cli.addOption(starttest);
    cli.addOption(reftest);
    cli.addOption(rectest);
    cli.addOption(dshots);
    cli.addOption(size);
    cli.addOption(noRecover);
    cli.addPositionalArgument("file", "Project (.wpaint) or image to open.", "[file...]");
    cli.process(app);

    if (cli.isSet(writeIcon)) return wp::writeIco(cli.value(writeIcon)) ? 0 : 1;

    // Scripted runs use their own settings folder, so they never touch your settings, recent files or recovery snapshots.
    const bool scripted = cli.isSet(selftest) || cli.isSet(shot) || cli.isSet(inktest) || cli.isSet(dshots) || cli.isSet(perf) ||
                          cli.isSet(animtest) || cli.isSet(starttest) || cli.isSet(reftest) || cli.isSet(rectest);
    if (scripted) {
        QStandardPaths::setTestModeEnabled(true);
        // One folder per kind of run, so different runs can go side by side without sharing settings.
        for (const QCommandLineOption* o : {&selftest, &shot, &inktest, &dshots, &perf, &animtest, &starttest, &reftest, &rectest})
            if (cli.isSet(*o)) { QApplication::setApplicationName(QString(WP_APP_NAME) + " " + o->names().first()); break; }
    }

    wp::AppState::I().load();
    // The one input router and the Windows Ink (WM_POINTER) filter. Both exist before any widget so every canvas can register.
    static wp::InputRouter router;
    router.setApiPref(wp::AppState::I().tablet.api);
    static wp::WinPointerFilter pointerFilter(&router);
    app.installNativeEventFilter(&pointerFilter);

    wp::MainWindow win;
    int w = 1500, h = 900;
    const QStringList parts = cli.value(size).split('x');
    if (parts.size() == 2) { w = parts[0].toInt(); h = parts[1].toInt(); }
    win.resize(w, h);

    if (scripted) {
        win.setSuppressPrompts(true);
        win.show();
        QApplication::processEvents();
        if (cli.isSet(selftest)) return wp::runSelfTest(win, cli.value(selftest));
        if (cli.isSet(animtest)) return wp::runAnimTest(win, cli.value(animtest));
        if (cli.isSet(starttest)) return wp::runStartTest(win, cli.value(starttest));
        if (cli.isSet(reftest)) return wp::runReferenceTest(win, cli.value(reftest));
        if (cli.isSet(rectest)) return wp::runRecordTest(win, cli.value(rectest));
        if (cli.isSet(perf)) return wp::runPerf(win, cli.value(perf));
        if (cli.isSet(dshots)) return wp::runDialogShots(win, cli.value(dshots));
        if (cli.isSet(inktest)) return wp::runInkInjectTest(win, cli.value(inktest));
        win.openFirstDocumentIfNone();
        QApplication::processEvents();
        QTimer::singleShot(300, [&] {
            win.grab().save(cli.value(shot));
            QApplication::quit();
        });
        return app.exec();
    }

    win.show();
    if (!cli.isSet(noRecover)) win.checkRecovery();
    for (const QString& f : cli.positionalArguments()) win.openFile(f);
    // Nothing opened or restored: show the start menu (unless it was switched off there).
    if (win.sessionCount() == 0 && wp::AppState::I().settings().value("ui/startScreen", true).toBool()) {
        win.showStartScreen();
    } else {
        win.openFirstDocumentIfNone();
    }
    QTimer::singleShot(400, &win, [&win] { win.askAboutTablet(); });     // does nothing once it has been answered
    const int rc = app.exec();
    wp::AppState::I().save();
    return rc;
}
