#include "Theme.h"

namespace wp {
Theme Theme::dark_() {
    Theme t;
    t.dark = true;
    t.workspace = QColor("#1a1b1d");
    t.panel = QColor("#26282b");
    t.panelAlt = QColor("#303338");
    t.border = QColor("#3a3d43");
    t.text = QColor("#ebe5d8");
    t.textDim = QColor("#a39e92");
    t.accent = QColor("#5ee0b4");
    t.accentText = QColor("#0d2a21");
    t.canvasSurround = QColor("#2a2a2a");
    t.danger = QColor("#e8715c");
    return t;
}
Theme Theme::light_() {
    Theme t;
    t.dark = false;
    t.workspace = QColor("#dedcd6");
    t.panel = QColor("#f1efea");
    t.panelAlt = QColor("#e4e1da");
    t.border = QColor("#c4c0b7");
    t.text = QColor("#25231f");
    t.textDim = QColor("#6d685e");
    t.accent = QColor("#0f9e74");
    t.accentText = QColor("#ffffff");
    t.canvasSurround = QColor("#c9c7c2");
    t.danger = QColor("#c2412d");
    return t;
}
QString buildStyleSheet(const Theme& t, double s) {
    auto px = [&](double v) { return QString::number(int(v * s + 0.5)) + "px"; };
    const QString ws = t.workspace.name(), pn = t.panel.name(), pa = t.panelAlt.name(), bd = t.border.name();
    const QString tx = t.text.name(), td = t.textDim.name(), ac = t.accent.name(), at = t.accentText.name();
    QString q;
    q += QString("* { font-size: %1; }").arg(px(12));
    q += QString("QMainWindow, QDialog { background: %1; color: %2; }").arg(ws, tx);
    q += QString("QWidget { color: %1; }").arg(tx);
    q += QString("QDockWidget { color: %1; titlebar-close-icon: none; }").arg(tx);
    q += QString("QDockWidget::title { background: %1; padding: %2 %3; border-bottom: 1px solid %4; text-align: left; }").arg(pa, px(3), px(6), bd);
    q += QString("QDockWidget > QWidget { background: %1; }").arg(pn);
    q += QString("QToolBar { background: %1; border: none; spacing: %2; padding: %3; }").arg(pn, px(2), px(2));
    q += QString("QToolBar#toolStrip { border-right: 1px solid %1; }").arg(bd);
    q += QString("QToolBar#contextStrip { border-bottom: 1px solid %1; }").arg(bd);
    q += QString("QToolButton { background: transparent; border: 1px solid transparent; border-radius: %1; padding: %2; }").arg(px(4), px(3));
    q += QString("QToolButton:hover { background: %1; }").arg(pa);
    q += QString("QToolButton:checked { background: %1; border: 1px solid %2; }").arg(pa, ac);
    q += QString("QToolButton:pressed { background: %1; }").arg(bd);
    q += QString("QToolButton#chip { border: 1px solid %1; padding: %2 %3; background: transparent; }").arg(bd, px(3), px(6));
    q += QString("QToolButton#chip:checked { border: 1px solid %1; background: %2; }").arg(ac, pa);
    q += QString("QMenuBar { background: %1; color: %2; } QMenuBar::item { padding: %3 %4; background: transparent; } QMenuBar::item:selected { background: %5; }").arg(pn, tx, px(3), px(8), pa);
    q += QString("QMenu { background: %1; border: 1px solid %2; padding: %3; } QMenu::item { padding: %4 %5; } QMenu::item:selected { background: %6; color: %7; } QMenu::separator { height: 1px; background: %2; margin: %3 %8; }")
              .arg(pn, bd, px(3), px(4), px(22), ac, at, px(6));
    q += QString("QPushButton { background: %1; border: 1px solid %2; border-radius: %3; padding: %4 %5; } QPushButton:hover { border-color: %6; } QPushButton:pressed { background: %2; } QPushButton:checked { background: %6; color: %7; } QPushButton:default { border-color: %6; }")
              .arg(pa, bd, px(4), px(4), px(10), ac, at);
    q += QString("QPushButton:disabled { color: %1; }").arg(td);
    q += QString("QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit { background: %1; border: 1px solid %2; border-radius: %3; padding: %4 %5; selection-background-color: %6; selection-color: %7; }")
              .arg(ws, bd, px(3), px(2), px(4), ac, at);
    q += QString("QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: %1; }").arg(ac);
    q += QString("QComboBox::drop-down { border: none; width: %1; } QComboBox QAbstractItemView { background: %2; border: 1px solid %3; selection-background-color: %4; selection-color: %5; }").arg(px(16), pn, bd, ac, at);
    q += QString("QSlider::groove:horizontal { height: %1; background: %2; border-radius: %3; } QSlider::handle:horizontal { background: %4; width: %5; margin: -%6 0; border-radius: %7; } QSlider::sub-page:horizontal { background: %4; border-radius: %3; }")
              .arg(px(4), bd, px(2), ac, px(12), px(5), px(6));
    q += QString("QCheckBox, QRadioButton { spacing: %1; } QCheckBox::indicator { width: %2; height: %2; border: 1px solid %3; border-radius: %4; background: %5; } QCheckBox::indicator:checked { background: %6; border-color: %6; }")
              .arg(px(6), px(13), bd, px(3), ws, ac);
    q += QString("QTabBar::tab { background: %1; color: %2; padding: %3 %4; border: 1px solid %5; border-bottom: none; margin-right: 1px; border-top-left-radius: %6; border-top-right-radius: %6; } QTabBar::tab:selected { background: %7; color: %8; border-bottom: 2px solid %9; } QTabBar::tab:hover { color: %8; }")
              .arg(ws, td, px(4), px(10), bd, px(4), pn, tx, ac);
    q += QString("QTabWidget::pane { border: 1px solid %1; background: %2; top: -1px; }").arg(bd, pn);
    q += QString("QListView, QListWidget, QTreeView, QTableWidget { background: %1; border: 1px solid %2; alternate-background-color: %3; } QListView::item:selected, QTableWidget::item:selected { background: %4; color: %5; } QHeaderView::section { background: %6; color: %7; border: none; padding: %8; }")
              .arg(pn, bd, pa, ac, at, pa, td, px(3));
    q += QString("QScrollBar:vertical { background: %1; width: %2; margin: 0; } QScrollBar::handle:vertical { background: %3; border-radius: %4; min-height: %5; } QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; } QScrollBar:horizontal { background: %1; height: %2; } QScrollBar::handle:horizontal { background: %3; border-radius: %4; min-width: %5; }")
              .arg(pn, px(10), bd, px(4), px(24));
    q += QString("QStatusBar { background: %1; color: %2; border-top: 1px solid %3; } QStatusBar::item { border: none; }").arg(pn, td, bd);
    q += QString("QToolTip { background: %1; color: %2; border: 1px solid %3; padding: %4; }").arg(pa, tx, ac, px(3));
    q += QString("QGroupBox { border: 1px solid %1; border-radius: %2; margin-top: %3; padding-top: %4; } QGroupBox::title { subcontrol-origin: margin; left: %5; padding: 0 %6; color: %7; }").arg(bd, px(5), px(9), px(6), px(8), px(3), td);
    q += QString("QLabel#dim { color: %1; } QLabel#hint { color: %1; }").arg(td);
    q += QString("QProgressBar { background: %1; border: 1px solid %2; border-radius: %3; text-align: center; } QProgressBar::chunk { background: %4; }").arg(ws, bd, px(3), ac);
    q += QString("QSplitter::handle { background: %1; }").arg(bd);
    q += QString("QTabBar#docTabs::tab { padding: %1 %2; }").arg(px(4), px(12));
    return q;
}
} // namespace wp
