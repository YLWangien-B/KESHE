/* =============================================================================
 *  qt_widgets.cpp  —  号源格子与排版小工具的实现
 * ========================================================================== */
#include "qt_widgets.h"

#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QTableWidget>
#include <QToolTip>
#include <QPushButton>
#include <QVBoxLayout>

#include "qt_common.h"
#include "service_extra.h"

namespace qt {

// =============================================================================
//  SlotGrid
// =============================================================================
SlotGrid::SlotGrid(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);  // 不按键也能收到 mouseMove，用于悬停高亮
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumWidth(510);
}

void SlotGrid::setDoctor(int doctor) {
  doctor_ = doctor;
  hoverDay_ = hoverSlot_ = -1;
  update();
}

void SlotGrid::setFirstDay(int day) {
  if (firstDay_ == day) return;
  firstDay_ = day;
  hoverDay_ = hoverSlot_ = -1;
  update();
}

void SlotGrid::setSelection(int day, int slot) {
  if (day < firstDay_ || day >= firstDay_ + kMaxDay || slot < 0 || slot >= 2) return;
  selDay_ = day;
  selSlot_ = slot;
  update();
}

QSize SlotGrid::sizeHint() const {
  const int w = kLeftLabelW + kMaxDay * (kCellW + kGap) + kGap;
  const int h = kHeaderH + 2 * (kCellH + kGap) + kGap;
  return QSize(w, h);
}

QRect SlotGrid::cellRect(int day, int slot) const {
  const int cell = (width() - kLeftLabelW - kGap) / kMaxDay - kGap;
  const int x = kLeftLabelW + kGap + day * (cell + kGap);
  const int y = kHeaderH + kGap + slot * (kCellH + kGap);
  return QRect(x, y, cell, kCellH);
}

bool SlotGrid::cellAt(int x, int y, int* day, int* slot) const {
  for (int d = 0; d < kMaxDay; ++d) {
    for (int s = 0; s < 2; ++s) {
      if (cellRect(d, s).contains(x, y)) {
        *day = firstDay_ + d;
        *slot = s;
        return true;
      }
    }
  }
  return false;
}

void SlotGrid::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);

  shared::Lock lock;
  Hospital& h = db();

  // ---- 顶部表头：周一..周日 ----
  QFont bold = font();
  bold.setBold(true);
  p.setFont(bold);
  p.setPen(QColor(0x40, 0x52, 0x48));
  for (int d = 0; d < kMaxDay; ++d) {
    const QRect r(cellRect(d, 0).x(), 4, cellRect(d, 0).width(), kHeaderH - 6);
    p.drawText(r, Qt::AlignCenter, dayText(firstDay_ + d));
  }

  // ---- 左侧行标签：上午 / 下午 ----
  for (int s = 0; s < 2; ++s) {
    const QRect r(0, kHeaderH + kGap + s * (kCellH + kGap), kLeftLabelW - 8, kCellH);
    p.drawText(r, Qt::AlignRight | Qt::AlignVCenter, slotText(s));
  }

  // ---- 格子 ----
  QFont small = font();
  small.setPixelSize(13);
  for (int d = 0; d < kMaxDay; ++d) {
    for (int s = 0; s < 2; ++s) {
      const QRect r = cellRect(d, s);
      const int day = firstDay_ + d;
      const SlotState st = slotState(h, doctor_, day, s);

      const bool busy = state().loggedIn && st != SLOT_NONE && st != SLOT_STOPPED &&
                        BookingOps::sameSlotConflict(h, state().patient, day, s);
      const bool open = st == SLOT_OK || st == SLOT_TIGHT;
      p.setBrush(busy ? QColor("#eee9f4") :
                 st == SLOT_OK ? QColor("#e5efe7") :
                 st == SLOT_TIGHT ? QColor("#fbefda") :
                 st == SLOT_FULL ? QColor("#f6e5e7") : QColor("#eff1ed"));

      // 边框：选中 > 悬停 > 普通
      const bool selected = (day == selDay_ && s == selSlot_);
      const bool hovered = (day == hoverDay_ && s == hoverSlot_);
      QPen pen;
      if (selected) {
        pen = QPen(QColor("#327153"), 2.5);
      } else if (hovered) {
        pen = QPen(QColor(0x75, 0x91, 0x82), 1.5);
      } else {
        pen = QPen(QColor(0xCD, 0xD7, 0xCE), 1.0);
      }
      p.setPen(pen);
      p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 5, 5);

      // 文字：有排班就「余/总」，没排班就「不出诊」
      p.setFont(small);
      if (busy) {
        p.setPen(QColor("#65407a"));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("已约时段"));
      } else if (st == SLOT_NONE) {
        p.setPen(QColor(0x56, 0x65, 0x5D));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("不出诊"));
      } else if (st == SLOT_STOPPED) {
        p.setPen(QColor(0x85, 0x3B, 0x42));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("停诊"));
      } else {
        const int left = h.remaining(doctor_, day, s);
        const int quota = h.scheduleAt(doctor_, day, s).quota;
        // 选中格用深色字压在浅色底上，其余用白字
        p.setPen(!open ? QColor("#9d3442") : st == SLOT_TIGHT ? QColor("#80531b") : QColor("#2d644e"));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("%1 / %2").arg(left).arg(quota));
      }
    }
  }
}

void SlotGrid::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  int day = -1, slot = -1;
  if (!cellAt(event->pos().x(), event->pos().y(), &day, &slot)) return;

  // 停诊与未排班的格子也能选中，以便找到同一时段的替代医生。
  setSelection(day, slot);
  Q_EMIT slotClicked(day, slot);
}

void SlotGrid::mouseMoveEvent(QMouseEvent* event) {
  int day = -1, slot = -1;
  const bool hit = cellAt(event->pos().x(), event->pos().y(), &day, &slot);
  if (hit) {
    if (day != hoverDay_ || slot != hoverSlot_) {
      hoverDay_ = day;
      hoverSlot_ = slot;
      update();
    }
    shared::Lock lock;
    Hospital& h = db();
    QString tip = dayText(day) + slotText(slot) + QStringLiteral("：") +
                  slotStateText(h, doctor_, day, slot);
    if (slotState(h, doctor_, day, slot) != SLOT_NONE)
      tip += QStringLiteral("（余 %1，共 %2）")
                 .arg(h.remaining(doctor_, day, slot))
                 .arg(h.scheduleAt(doctor_, day, slot).quota);
    QToolTip::showText(event->globalPosition().toPoint(), tip, this);
  } else if (hoverDay_ != -1) {
    hoverDay_ = hoverSlot_ = -1;
    update();
  }
}

void SlotGrid::leaveEvent(QEvent*) {
  hoverDay_ = hoverSlot_ = -1;
  update();
}

// =============================================================================
//  排版小工具
// =============================================================================
EmptyState::EmptyState(const QString& title, const QString& detail, const QString& action, QWidget* parent)
    : QFrame(parent) {
  setProperty("panel", "empty");
  setStyleSheet(QStringLiteral("QFrame[panel='empty']{background:white;border:1px solid #d9e0d9;border-radius:5px;}"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(24, 20, 24, 20);
  layout->setSpacing(8);
  layout->addStretch();
  auto* heading = makePageTitle(title);
  heading->setAlignment(Qt::AlignCenter);
  heading->setStyleSheet(QStringLiteral("font-size:18px;font-weight:600;color:#20382d;"));
  layout->addWidget(heading);
  auto* hint = makeHint(detail);
  hint->setAlignment(Qt::AlignCenter);
  layout->addWidget(hint);
  action_ = new QPushButton(action, this);
  action_->setObjectName(QStringLiteral("primary"));
  layout->addSpacing(4);
  layout->addWidget(action_, 0, Qt::AlignHCenter);
  layout->addStretch();
}

QLabel* makePageTitle(const QString& text) {
  auto* label = new QLabel(text);
  label->setStyleSheet(styleTitle());
  return label;
}

QLabel* makeHint(const QString& text) {
  auto* label = new QLabel(text);
  label->setStyleSheet(styleHint());
  label->setWordWrap(true);
  return label;
}

void setupReadOnlyTable(QTableWidget* table, int rows, int cols, const QStringList& headers,
                        bool stretchLast) {
  table->setRowCount(rows);
  table->setColumnCount(cols);
  if (!headers.isEmpty()) table->setHorizontalHeaderLabels(headers);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);  // 只读
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setAlternatingRowColors(true);
  table->verticalHeader()->setVisible(false);  // 不显示行号
  table->horizontalHeader()->setStretchLastSection(stretchLast);
  // 允许拖动列宽调整（默认是 Interactive，这里显式写出来便于理解）
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  table->setWordWrap(false);
}

void markRow(QTableWidget* table, int row, bool marked) {
  if (row < 0 || row >= table->rowCount()) return;
  const QColor bg = marked ? QColor(0xFA, 0xEC, 0xCD) : QColor(Qt::transparent);
  for (int c = 0; c < table->columnCount(); ++c) {
    if (QTableWidgetItem* it = table->item(row, c)) it->setBackground(bg);
  }
}

}  // namespace qt
