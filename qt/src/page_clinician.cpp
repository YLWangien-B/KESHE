#include "page_clinician.h"

#include <QComboBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "qt_state.h"
#include "shared_db.h"

namespace qt {

namespace {
constexpr int kDaytimeSlots = 2;
}

ClinicianRosterPage::ClinicianRosterPage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->addWidget(makePageTitle(QStringLiteral("我的排班")));
  identity_ = makeHint(QString());
  identity_->setTextFormat(Qt::PlainText);
  auto* dates = new QHBoxLayout();
  dates->addWidget(identity_, 1);
  weeks_ = new QComboBox(this);
  weeks_->setObjectName(QStringLiteral("clinicianWeeks"));
  dates->addWidget(weeks_);
  layout->addLayout(dates);
  connect(weeks_, &QComboBox::activated, this, [this]() { refreshPage(); });

  roster_ = new QTableWidget(this);
  roster_->setObjectName(QStringLiteral("clinicianRoster"));
  QStringList days;
  for (int day = 0; day < kMaxDay; ++day) days << dayText(ClinicCalendar::today() + day);
  setupReadOnlyTable(roster_, kDaytimeSlots, kMaxDay, days, false);
  roster_->setVerticalHeaderLabels({slotText(0), slotText(1)});
  roster_->verticalHeader()->setVisible(true);
  roster_->verticalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  roster_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  roster_->setSelectionMode(QAbstractItemView::NoSelection);
  roster_->setMinimumHeight(176);
  roster_->setWordWrap(true);
  layout->addWidget(roster_);

  summary_ = makeHint(QString());
  layout->addWidget(summary_);
  auto* queue = new QPushButton(QStringLiteral("返回接诊队列"), this);
  connect(queue, &QPushButton::clicked, this, [this]() {
    if (auto* main = qobject_cast<MainWindow*>(window())) main->switchPage(PAGE_QUEUE);
  });
  layout->addWidget(queue, 0, Qt::AlignLeft);
  layout->addStretch(1);
}

void ClinicianRosterPage::refreshPage() {
  shared::Lock lock;
  Hospital& h = db();
  const int doctor = staffDoctorId(h);
  if (doctor < 0) {
    roster_->clearContents();
    identity_->setText(QStringLiteral("当前医生编号不可用，请向管理端核对。"));
    summary_->clear();
    return;
  }

  fillCalendarWeeks(weeks_, weeks_->currentData().toInt());
  const int first = weeks_->currentData().toInt();
  QStringList headers;
  for (int offset = 0; offset < kMaxDay; ++offset) headers << dayText(first + offset);
  roster_->setHorizontalHeaderLabels(headers);

  const auto& clinician = h.doctors[doctor];
  identity_->setText(QStringLiteral("%1  ·  %2  ·  %3")
                         .arg(doctorLabel(h, doctor), deptName(h, clinician.dept),
                              roomLabel(h, clinician.room)));
  int active = 0, stopped = 0;
  for (int day = 0; day < kMaxDay; ++day) {
    for (int slot = 0; slot < kDaytimeSlots; ++slot) {
      const auto shift = h.scheduleAt(doctor, first + day, slot);
      QString text = QStringLiteral("未排班");
      QColor background(QStringLiteral("#f1f3ef"));
      QColor foreground(QStringLiteral("#5b685f"));
      if (shift.assigned) {
        if (shift.stopped) {
          ++stopped;
          text = QStringLiteral("已停诊");
          background = QColor(QStringLiteral("#f7e9e2"));
          foreground = QColor(QStringLiteral("#853a2c"));
        } else {
          ++active;
          text = QStringLiteral("出诊\n已用 %1 / %2").arg(shift.booked).arg(shift.quota);
          background = QColor(QStringLiteral("#e2ede3"));
          foreground = QColor(QStringLiteral("#285139"));
        }
      }
      auto* item = new QTableWidgetItem(text);
      item->setTextAlignment(Qt::AlignCenter);
      item->setBackground(background);
      item->setForeground(foreground);
      roster_->setItem(slot, day, item);
    }
  }
  summary_->setText(QStringLiteral("所选日期范围出诊 %1 个时段 · 停诊 %2 个时段。排班变更后会同步更新。")
                        .arg(active).arg(stopped));
}

}  // namespace qt
