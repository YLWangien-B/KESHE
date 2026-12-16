#pragma once
#include <QApplication>
#include <QPalette>

namespace qt {
inline void applyTheme(QApplication& app) {
  QApplication::setStyle(QStringLiteral("Fusion"));
  QPalette palette;
  palette.setColor(QPalette::Window, QColor("#f5f6f3"));
  palette.setColor(QPalette::Base, Qt::white);
  palette.setColor(QPalette::AlternateBase, QColor("#f7f8f5"));
  palette.setColor(QPalette::Button, Qt::white);
  palette.setColor(QPalette::WindowText, QColor("#23342d"));
  palette.setColor(QPalette::Text, QColor("#23342d"));
  palette.setColor(QPalette::ButtonText, QColor("#23342d"));
  palette.setColor(QPalette::Highlight, QColor("#dcebe2"));
  palette.setColor(QPalette::HighlightedText, QColor("#183e32"));
  palette.setColor(QPalette::PlaceholderText, QColor("#68766d"));
  for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
    palette.setColor(QPalette::Disabled, role, QColor("#657169"));
  app.setPalette(palette);
  app.setStyleSheet(QStringLiteral(R"(
    QWidget { font-family:'Microsoft YaHei UI'; font-size:14px; }
    QMenuBar, QToolBar, QStatusBar { background:#ffffff; }
    QToolBar { padding:8px 14px; border:none; border-bottom:1px solid #d9e0d9; spacing:8px; }
    QToolButton { padding:6px; }
    QToolButton:hover { background:#e9efea; }
    QStatusBar { border-top:1px solid #d9e0d9; }
    QStatusBar QLabel { font-size:12px; color:#58685f; }
    QDockWidget::title { background:#ecefe9; padding:6px 10px; }
    QPushButton { background:#ffffff; border:1px solid #cdd8d0; border-radius:5px; padding:7px 13px; }
    QPushButton:hover { background:#ebf2ec; border-color:#90aa99; }
    QPushButton:pressed { background:#e0ebe3; }
    QPushButton:disabled { background:#eff1ee; color:#657169; border-color:#dde3dd; }
    QPushButton#primary:enabled { background:#285d48; border-color:#285d48; color:white; font-weight:600; }
    QPushButton#primary:hover { background:#1f4d3b; }
    QPushButton#primary:focus { border:2px solid #aac5b4; padding:6px 12px; }
    QLineEdit, QComboBox, QSpinBox, QPlainTextEdit { background:white; border:1px solid #cdd8d0; border-radius:4px; padding:5px 8px; min-height:20px; }
    QLineEdit:focus, QComboBox:focus, QPushButton:focus, QPlainTextEdit:focus { border-color:#54836b; }
    QTableView, QListWidget { border:1px solid #d9e0d9; gridline-color:#e1e7e0; }
    QTableView::item { padding:5px 3px; }
    QHeaderView::section { background:#e8ede7; color:#41574b; border:none; border-bottom:1px solid #d2ddd4; padding:7px; }
    QGroupBox { border:1px solid #d9e0d9; border-radius:6px; margin-top:14px; padding:10px; }
    QGroupBox::title { subcontrol-origin:margin; left:10px; padding:0 5px; color:#41574b; }
    QTabWidget::pane { border:0; border-top:1px solid #dde5dd; }
    QTabBar::tab { padding:9px 17px; color:#526259; border-bottom:2px solid transparent; }
    QTabBar::tab:selected { color:#285d48; border-color:#285d48; font-weight:600; }
    QToolTip { background:#263f33; color:white; border:1px solid #263f33; padding:4px; }
  )"));
}
}  // namespace qt
