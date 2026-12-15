#pragma once
#include <QApplication>
#include <QPalette>

namespace qt {
inline void applyTheme(QApplication& app) {
  // Fusion 风格：在 Windows 上也能得到稳定一致的外观，不受系统主题影响
  QApplication::setStyle(QStringLiteral("Fusion"));
  // 统一画布和原生控件的底色，避免浅色系统主题下白字落到白底上。
  QPalette palette;
  palette.setColor(QPalette::Window, QColor("#101923"));
  palette.setColor(QPalette::Base, QColor("#14202d"));
  palette.setColor(QPalette::AlternateBase, QColor("#1a2938"));
  palette.setColor(QPalette::Button, QColor("#24384b"));
  palette.setColor(QPalette::Highlight, QColor("#215e84"));
  for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
    palette.setColor(role, QColor("#e2ecf6"));
    palette.setColor(QPalette::Disabled, role, QColor("#8c9eb2"));
  }
  app.setPalette(palette);
  app.setStyleSheet(QStringLiteral(R"(
    QWidget { font-family:'Microsoft YaHei UI'; font-size:13px; }
    QToolBar { background:#172637; padding:5px 10px; border:none; spacing:8px; }
    QToolButton { padding:6px; }
    QPushButton { background:#22384e; border:1px solid #36536d; border-radius:6px; padding:6px 12px; color:#e0efff; }
    QPushButton:hover { background:#2c4863; border-color:#6da9d3; }
    QPushButton:pressed { background:#152e43; }
    QPushButton:disabled { background:#1a2836; color:#8192a4; border-color:#293b4d; }
    QPushButton#primary:enabled { background:#56ddc4; border-color:#56ddc4; color:#08282d; font-weight:bold; }
    QPushButton#primary:hover { background:#88efdb; }
    QPushButton#noticeButton { color:#93e7dc; }
    QLineEdit, QComboBox, QSpinBox { background:#162535; border:1px solid #36506a; border-radius:5px; padding:5px 8px; min-height:19px; }
    QLineEdit:focus, QComboBox:focus, QPushButton:focus { border-color:#65cfc6; }
    QTableView, QPlainTextEdit, QListWidget { border:1px solid #2a4156; gridline-color:#293c4f; }
    QHeaderView::section { background:#203347; color:#c1d7eb; border:none; padding:6px; }
    QGroupBox { border:1px solid #2c4259; border-radius:8px; margin-top:12px; padding:10px; }
    QGroupBox::title { subcontrol-origin:margin; left:12px; padding:0 5px; color:#aaceea; }
    QTabWidget::pane { border:0; }
    QTabBar::tab { padding:9px 18px; background:#142233; border-bottom:2px solid #29394e; color:#aec2d6; }
    QTabBar::tab:selected { color:#7ae0cc; border-color:#56ddc4; }
    QStatusBar { color:#9cb3c8; }
    QStatusBar QLabel { font-size:12px; color:#9cb3c8; }
  )"));
}
}  // namespace qt
