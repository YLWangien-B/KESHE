/* =============================================================================
 *  page_schedule.cpp  —  排班展示页
 * ========================================================================== */
#include "page_schedule.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <QInputDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QListWidget>
#include <QPushButton>

#include "qt_app.h"
#include "qt_role.h"
#include "service_extra.h"
#include "qt_common.h"

namespace qt {

SchedulePage::SchedulePage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);

  layout->addWidget(makePageTitle(QStringLiteral("排班管理")));
  layout->addWidget(makeHint(QStringLiteral(
      "选择一个时段，查看号源和受影响的预约，或调整排班。")));

  // ---- 筛选行 ----
  auto* filterRow = new QHBoxLayout();
  filterRow->addWidget(new QLabel(QStringLiteral("视角："), this));
  modeCombo_ = new QComboBox(this);
  modeCombo_->setObjectName(QStringLiteral("scheduleViewMode"));
  modeCombo_->addItem(QStringLiteral("按医生（一个人一周的号源）"));
  modeCombo_->addItem(QStringLiteral("按科室汇总（全科医生对比）"));
  filterRow->addWidget(modeCombo_);

  doctorCombo_ = new QComboBox(this);
  doctorCombo_->setMinimumWidth(260);
  filterRow->addWidget(doctorCombo_);

  deptCombo_ = new QComboBox(this);
  deptCombo_->setMinimumWidth(160);
  filterRow->addWidget(deptCombo_);

  weeks_ = new QComboBox(this);
  weeks_->setObjectName(QStringLiteral("scheduleWeeks"));
  filterRow->addWidget(weeks_);
  filterRow->addStretch(1);
  hintLabel_ = makeHint(QString());
  filterRow->addWidget(hintLabel_);
  layout->addLayout(filterRow);

  // ---- 管理端才有的一行：停诊 / 恢复出诊（扩展要求第 2 条）----
  auto* adminRow = new QHBoxLayout();
  selLabel_ = makeHint(QStringLiteral("未选中格子。点一下号源格子选中它，再点「设为停诊」。"));
  adminRow->addWidget(selLabel_, 1);
  quotaBtn_ = new QPushButton(QStringLiteral("调整号源"), this);
  quotaBtn_->setObjectName(QStringLiteral("primary"));
  quotaBtn_->setEnabled(false);
  quotaBtn_->setVisible(isAdmin());
  connect(quotaBtn_, &QPushButton::clicked, this, &SchedulePage::onEditQuota);
  adminRow->addWidget(quotaBtn_);
  stopBtn_ = new QPushButton(QStringLiteral("设为停诊"), this);
  stopBtn_->setEnabled(false);
  stopBtn_->setToolTip(QStringLiteral("把选中的时段停掉，并通知该时段已预约的患者改约"));
  adminRow->addWidget(stopBtn_);
  resumeBtn_ = new QPushButton(QStringLiteral("恢复出诊"), this);
  resumeBtn_->setEnabled(false);
  adminRow->addWidget(resumeBtn_);
  shiftBtn_ = new QPushButton(QStringLiteral("换班…"), this);
  shiftBtn_->setEnabled(false);
  shiftBtn_->setToolTip(QStringLiteral("把该时段的坐诊医生换成另一位；号源带着已有预约一起转移"));
  adminRow->addWidget(shiftBtn_);
  layout->addLayout(adminRow);
  // 患者端没有这两个按钮
  const bool adminVisible = isAdmin();
  stopBtn_->setVisible(adminVisible);
  resumeBtn_->setVisible(adminVisible);
  shiftBtn_->setVisible(adminVisible);
  selLabel_->setVisible(adminVisible);

  connect(stopBtn_, &QPushButton::clicked, this, &SchedulePage::onStopClicked);
  connect(resumeBtn_, &QPushButton::clicked, this, &SchedulePage::onResumeClicked);
  connect(shiftBtn_, &QPushButton::clicked, this, &SchedulePage::onShiftClicked);

  // ---- 两张表放在 QStackedWidget 里，按视角切换 ----
  views_ = new QStackedWidget(this);

  doctorTable_ = new QTableWidget(this);
  doctorTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  doctorTable_->setSelectionMode(QAbstractItemView::SingleSelection);
  doctorTable_->horizontalHeader()->setStretchLastSection(false);
  // 按医生视图正好 7 天，等分列宽最整齐
  doctorTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  doctorTable_->verticalHeader()->setVisible(true);
  views_->addWidget(doctorTable_);

  deptTable_ = new QTableWidget(this);
  deptTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  deptTable_->setSelectionMode(QAbstractItemView::SingleSelection);
  deptTable_->horizontalHeader()->setStretchLastSection(false);
  // 按科室汇总是 15 列，按内容自适应
  deptTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  views_->addWidget(deptTable_);

  views_->setMinimumHeight(132);
  views_->setMaximumHeight(200);
  layout->addWidget(views_, 1);
  impact_ = makeHint(QStringLiteral("选择时段后，可在这里核对受影响的有效预约。"));
  layout->addWidget(impact_);
  visits_ = new QTableWidget(this);
  setupReadOnlyTable(visits_, 0, 5, {QStringLiteral("凭证号"), QStringLiteral("患者"),
      QStringLiteral("接诊医生"), QStringLiteral("时段"), QStringLiteral("候诊状态")});
  visits_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  layout->addWidget(visits_, 1);

  connect(modeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &SchedulePage::onModeChanged);
  connect(doctorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &SchedulePage::onDoctorChanged);
  connect(deptCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &SchedulePage::onDeptChanged);
  connect(modeCombo_, &QComboBox::activated, this, [this]() { clearChoice(); });
  connect(weeks_, &QComboBox::activated, this, [this]() {
    clearChoice();
    onModeChanged(modeCombo_->currentIndex());
  });
  connect(doctorTable_, &QTableWidget::cellClicked, this, &SchedulePage::onCellActivated);
  connect(deptTable_, &QTableWidget::cellClicked, this, &SchedulePage::onCellActivated);
}

void SchedulePage::refreshPage() {
  fillCalendarWeeks(weeks_, weeks_->currentData().toInt());
  rebuildDoctorCombos();
  rebuildDeptCombo();
  if (state().scheduleDoctor >= 0) {
    QSignalBlocker mode(modeCombo_), doctor(doctorCombo_);
    modeCombo_->setCurrentIndex(0);
    doctorCombo_->setCurrentIndex(state().scheduleDoctor);
    state().scheduleDoctor = -1;
    selDoctor_ = -1;
  }
  onModeChanged(modeCombo_->currentIndex());
}

// 医生下拉框：按「编号 姓名（科室 · 职称）」列出
void SchedulePage::rebuildDoctorCombos() {
  Hospital& h = db();
  const int keep = doctorCombo_->currentIndex();
  QSignalBlocker block(doctorCombo_);
  doctorCombo_->clear();
  for (int i = 0; i < h.doctors.size(); ++i) {
    doctorCombo_->addItem(QStringLiteral("%1  %2（%3 · %4）")
                              .arg(QString::fromUtf8(h.doctors[i].code),
                                   QString::fromUtf8(h.doctors[i].name), deptName(h, h.doctors[i].dept),
                                   QString::fromUtf8(h.doctors[i].title)));
  }
  if (keep >= 0 && keep < doctorCombo_->count())
    doctorCombo_->setCurrentIndex(keep);
  else if (doctorCombo_->count() > 0)
    doctorCombo_->setCurrentIndex(0);
}

void SchedulePage::rebuildDeptCombo() {
  Hospital& h = db();
  const int keep = deptCombo_->currentIndex();
  QSignalBlocker block(deptCombo_);
  deptCombo_->clear();
  for (int i = 0; i < h.depts.size(); ++i)
    deptCombo_->addItem(QStringLiteral("%1  %2").arg(QString::fromUtf8(h.depts[i].code),
                                                     deptName(h, i)));
  if (keep >= 0 && keep < deptCombo_->count())
    deptCombo_->setCurrentIndex(keep);
  else if (deptCombo_->count() > 0)
    deptCombo_->setCurrentIndex(0);
}

void SchedulePage::onModeChanged(int index) {
  const bool byDoctor = (index == 0);
  doctorCombo_->setVisible(byDoctor);
  deptCombo_->setVisible(!byDoctor);
  views_->setCurrentIndex(byDoctor ? 0 : 1);
  views_->setFixedHeight(byDoctor ? 128 : 211);
  if (byDoctor)
    fillByDoctor();
  else
    fillByDept();
  restoreChoice();
}

void SchedulePage::onDoctorChanged(int) { clearChoice(); fillByDoctor(); }
void SchedulePage::onDeptChanged(int) { clearChoice(); fillByDept(); }

void SchedulePage::clearChoice() {
  selDoctor_ = selDay_ = selSlot_ = selVersion_ = -1;
  doctorTable_->setCurrentCell(-1, -1);
  deptTable_->setCurrentCell(-1, -1);
  for (auto* b : {quotaBtn_, stopBtn_, resumeBtn_, shiftBtn_}) b->setEnabled(false);
  quotaBtn_->setText(QStringLiteral("调整号源"));
  selLabel_->setText(QStringLiteral("先选择医生和时段"));
  impact_->setText(QStringLiteral("选择时段后，可在这里核对受影响的有效预约。"));
  visits_->setRowCount(0);
}

void SchedulePage::restoreChoice() {
  if (selDoctor_ < 0 || selDoctor_ >= db().doctors.size()) { clearChoice(); return; }
  const bool byDoctor = views_->currentIndex() == 0;
  auto* table = byDoctor ? doctorTable_ : deptTable_;
  const int offset = selDay_ - weeks_->currentData().toInt();
  if (offset < 0 || offset >= kMaxDay) { clearChoice(); return; }
  int row = selSlot_, col = offset;
  if (byDoctor && doctorCombo_->currentIndex() != selDoctor_) { clearChoice(); return; }
  if (!byDoctor) {
    col = 1 + 2 * offset + selSlot_;
    row = 0;
    while (row < table->rowCount() && table->item(row, col)->data(Qt::UserRole).toInt() != selDoctor_) ++row;
    if (row == table->rowCount()) { clearChoice(); return; }
  }
  table->setCurrentCell(row, col);
  onCellActivated(row, col);
}

void SchedulePage::onEditQuota() {
  Hospital& h = db();
  const int doc = selDoctor_, day = selDay_, slot = selSlot_;
  if (doc < 0 || doc >= h.doctors.size() || day < 0 || slot < 0) return;
  const bool existing = h.hasSchedule(doc, day, slot);
  const int used = existing ? h.scheduleAt(doc, day, slot).booked : 0;
  const int before = existing ? h.scheduleAt(doc, day, slot).quota : 10;
  const int version = selVersion_;
  const QString title = existing ? QStringLiteral("调整号源") : QStringLiteral("新增排班");
  bool ok = false;
  const int quota = QInputDialog::getInt(this, title,
      QStringLiteral("%1    %2\n已用 %3 个号，接诊上限不能低于已用数量。\n本时段最大接诊人数")
          .arg(doctorLabel(h, doc), timeText(day, slot)).arg(used),
      before, qMax(1, used), kMaxBook, 1, &ok);
  if (!ok) return;
  const auto result = ScheduleOps::setQuota(h, doc, day, slot, quota, version);
  if (result == ScheduleOps::SAVED) {
    notifier().ok(QStringLiteral("%1 %2 已设置为 %3 个号")
        .arg(doctorName(h, doc), timeText(day, slot)).arg(quota));
  } else if (result == ScheduleOps::CALENDAR_FULL) {
    notifier().warn(QStringLiteral("此演示已保存 28 个日期的排班变更，请另开一场隔离演示。"));
  } else {
    QMessageBox::warning(this, title, QStringLiteral("排班或已用号源发生变化，请核对最新数据后重试。"));
  }
  refreshPage();
}

// 按医生：2 行（上午/下午）× 7 天
void SchedulePage::fillByDoctor() {
  shared::Lock lock;
  Hospital& h = db();
  QtState& st = state();
  const int doctor = doctorCombo_->currentIndex();
  if (doctor < 0 || doctor >= h.doctors.size()) return;
  st.doctor = doctor;

  // 列 = 7 天，行 = 2 个时段。时段名放在行标题里，
  // 不再额外占一列「时段」——否则行标题和第一列会重复显示「上午/下午」。
  QStringList headers;
  const int first = weeks_->currentData().toInt();
  for (int d = 0; d < kMaxDay; ++d) headers << dayText(first + d);
  doctorTable_->setWordWrap(false);
  doctorTable_->setRowCount(2);
  doctorTable_->setColumnCount(kMaxDay);
  doctorTable_->setHorizontalHeaderLabels(headers);
  doctorTable_->setVerticalHeaderLabels({slotText(0), slotText(1)});
  doctorTable_->verticalHeader()->setVisible(true);
  doctorTable_->horizontalHeader()->setStretchLastSection(true);

  // 文案要跟角色一致：管理端点格子只是选中，并不会跳到预约页
  hintLabel_->setText(QStringLiteral("余号 / 总号源"));

  for (int s = 0; s < 2; ++s) {
    for (int d = 0; d < kMaxDay; ++d) {
      const int day = first + d;
      const SlotState state1 = slotState(h, doctor, day, s);
      QString text;
      if (state1 == SLOT_NONE)
        text = QStringLiteral("不出诊");
      else if (state1 == SLOT_STOPPED)
        text = QStringLiteral("停诊");
      else
        text = QStringLiteral("余 %1 / 共 %2").arg(h.remaining(doctor, day, s)).arg(
            h.scheduleAt(doctor, day, s).quota);

      auto* item = new QTableWidgetItem(text);
      item->setTextAlignment(Qt::AlignCenter);
      const QColor c = slotColor(state1);
      if (state1 == SLOT_NONE || state1 == SLOT_STOPPED) {
        item->setForeground(QColor(0x55, 0x65, 0x5D));
      } else {
        item->setBackground(QColor(c.red(), c.green(), c.blue(), 60));
      }
      doctorTable_->setItem(s, d, item);
    }
  }
  doctorTable_->resizeRowsToContents();
  doctorTable_->verticalHeader()->setDefaultSectionSize(42);
}

// 按科室汇总：每行一位医生，每列一个「周X + 时段」，格内余号
void SchedulePage::fillByDept() {
  shared::Lock lock;
  Hospital& h = db();
  const int dept = deptCombo_->currentIndex();
  if (dept < 0 || dept >= h.depts.size()) return;

  QVector<int> docs;
  for (int i = 0; i < h.doctors.size(); ++i)
    if (h.doctors[i].dept == dept) docs.append(i);

  const int first = weeks_->currentData().toInt();
  QStringList headers = {QStringLiteral("医生")};
  for (int d = 0; d < kMaxDay; ++d)
    for (int s = 0; s < 2; ++s) headers << dayText(first + d) + QLatin1Char(' ') + slotText(s);

  deptTable_->setWordWrap(false);
  deptTable_->setRowCount(docs.size());
  deptTable_->setColumnCount(headers.size());
  deptTable_->setHorizontalHeaderLabels(headers);
  deptTable_->setVerticalHeaderLabels(QStringList());  // 医生名放第一列

  hintLabel_->setText(QStringLiteral("%1 · %2 位医生    — 未排班").arg(deptName(h, dept)).arg(docs.size()));
  deptTable_->setToolTip(QStringLiteral("数字表示剩余号源"));

  for (int r = 0; r < docs.size(); ++r) {
    const int doc = docs[r];
    auto* nameItem = new QTableWidgetItem(QStringLiteral("%1 %2").arg(
        QString::fromUtf8(h.doctors[doc].code), QString::fromUtf8(h.doctors[doc].name)));
    deptTable_->setItem(r, 0, nameItem);
    for (int d = 0; d < kMaxDay; ++d) {
      for (int s = 0; s < 2; ++s) {
        const int col = 1 + d * 2 + s;
        const int day = first + d;
        const SlotState stt = slotState(h, doc, day, s);
        QString text;
        if (stt == SLOT_NONE || stt == SLOT_STOPPED)
          text = stt == SLOT_NONE ? QStringLiteral("—") : QStringLiteral("停诊");
        else
          text = QString::number(h.remaining(doc, day, s));
        auto* item = new QTableWidgetItem(text);
        item->setTextAlignment(Qt::AlignCenter);
        // 把「哪位医生 / 哪天 / 哪时段」记在格子上，点击时要用
        item->setData(Qt::UserRole, doc);
        item->setData(Qt::UserRole + 1, day);
        item->setData(Qt::UserRole + 2, s);
        if (stt != SLOT_NONE && stt != SLOT_STOPPED) {
          const QColor c = slotColor(stt);
          item->setBackground(QColor(c.red(), c.green(), c.blue(), 50));
        } else {
          item->setForeground(QColor(0x55, 0x65, 0x5D));
        }
        deptTable_->setItem(r, col, item);
      }
    }
  }
  deptTable_->resizeColumnsToContents();
  deptTable_->verticalHeader()->hide();
}

// 点格子：按角色分流。
//   患者端 —— 记下医生/日期/时段，跳到预约页去约（原来的行为）
//   管理端 —— 只把这一格选起来，供「设为停诊 / 恢复出诊」使用。
//             管理端不该被带到预约页（预约是患者的事）。
void SchedulePage::onCellActivated(int row, int col) {
  shared::Lock lock;
  QtState& st = state();
  Hospital& h = db();
  int doctor = -1, day = -1, slot = -1;

  if (views_->currentIndex() == 0) {
    // 按医生视图：行 = 时段，列 = 天
    doctor = doctorCombo_->currentIndex();
    slot = row;
    day = weeks_->currentData().toInt() + col;
  } else {
    // 按科室视图：格子上记了医生/日/时段
    QTableWidgetItem* item = deptTable_->item(row, col);
    if (!item || !item->data(Qt::UserRole).isValid()) { clearChoice(); return; }
    doctor = item->data(Qt::UserRole).toInt();
    day = item->data(Qt::UserRole + 1).toInt();
    slot = item->data(Qt::UserRole + 2).toInt();
  }
  if (doctor < 0 || !ClinicCalendar::editable(day) || slot < 0 || slot >= ClinicCalendar::kSlots) return;

  const SlotState ss = slotState(h, doctor, day, slot);

  // ---- 管理端：记住选中，启停诊/恢复按钮 ----
  if (isAdmin()) {
    selDoctor_ = doctor;
    selDay_ = day;
    selSlot_ = slot;
    const bool assigned = (ss != SLOT_NONE);
    selVersion_ = assigned ? h.scheduleAt(doctor, day, slot).version : -1;
    quotaBtn_->setEnabled(ss != SLOT_STOPPED);
    quotaBtn_->setText(assigned ? QStringLiteral("调整号源") : QStringLiteral("新增排班"));
    visits_->setRowCount(0);
    for (int i = 0; i < h.bookings.size(); ++i) {
      const Booking& b = h.bookings[i];
      if (b.doctor != doctor || b.day != day || b.slot != slot || b.status != BOOKED) continue;
      const int r = visits_->rowCount();
      visits_->insertRow(r);
      const QStringList cols{QString::fromUtf8(b.ticket), patientLabel(h, b.patient),
          doctorLabel(h, doctor), timeText(day, slot),
          h.visits.checkedIn[i] ? QStringLiteral("已签到") : QStringLiteral("未签到")};
      for (int c = 0; c < cols.size(); ++c) visits_->setItem(r, c, new QTableWidgetItem(cols[c]));
    }
    impact_->setText(assigned ? QStringLiteral("有效预约 %1 条    ·    已用号源 %2 个（含已完成）    ·    可约 %3 个")
        .arg(visits_->rowCount()).arg(h.scheduleAt(doctor, day, slot).booked).arg(h.remaining(doctor, day, slot))
        : QStringLiteral("该时段未排班，可点击「新增排班」设置接诊上限。"));
    stopBtn_->setEnabled(assigned && ss != SLOT_STOPPED);
    resumeBtn_->setEnabled(assigned && ss == SLOT_STOPPED);
    // 换班：只有「该时段正常出诊」才有意义 —— 不出诊没有人可换，
    // 已停诊的时段应该先恢复出诊再换班。
    shiftBtn_->setEnabled(assigned && ss != SLOT_STOPPED);
    selLabel_->setText(QStringLiteral("已选中：%1 · %2%3%4")
                           .arg(doctorName(h, doctor), dayText(day), slotText(slot),
                                ss == SLOT_STOPPED ? QStringLiteral("（当前已停诊）")
                                                   : QString()));
    return;
  }

  // ---- 患者端：不出诊/停诊的格子点了没意义，直接提示 ----
  if (ss == SLOT_NONE) {
    notifier().warn(QStringLiteral("%1 %2 不出诊，无法预约").arg(dayText(day), slotText(slot)));
    return;
  }
  if (ss == SLOT_STOPPED) {
    notifier().warn(QStringLiteral("%1 %2 已停诊").arg(dayText(day), slotText(slot)));
    return;
  }

  // 记下跳转意图，预约页 refreshPage 时会用它预填
  st.jumpToBooking = true;
  st.jumpDoctor = doctor;
  st.jumpDay = day;
  st.jumpSlot = slot;
  notifier().info(QStringLiteral("已选择 %1 %2 %3，跳到预约页")
                      .arg(doctorName(h, doctor), dayText(day), slotText(slot)));
  if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
}

// =============================================================================
//  扩展要求第 2 条：医生临时停诊时通知已预约患者
// =============================================================================
void SchedulePage::onStopClicked() {
  Hospital& h = db();
  if (selDoctor_ < 0) return;

  const int doc = selDoctor_, day = selDay_, slot = selSlot_;
  static Hospital scratch;  // 大对象不放在 GUI 线程的调用栈里
  int clock = -1;
  const auto plan = StopClinic::preview(h, doc, day, slot, scratch, clock);
  if (!plan.valid) { refreshPage(); return; }

  QDialog box(this);
  box.setWindowTitle(QStringLiteral("设为停诊"));
  box.setObjectName(QStringLiteral("stopPreview"));
  box.resize(580, 360);
  auto* layout = new QVBoxLayout(&box);
  layout->setContentsMargins(20, 18, 20, 18);
  layout->setSpacing(12);
  layout->addWidget(makePageTitle(QStringLiteral("停诊前核对  ·  %1  %2")
      .arg(doctorName(scratch, doc), timeText(day, slot))));
  auto* summary = makeHint(QStringLiteral("有效预约 %1 条    /    自动改约 %2 条    /    取消后需自行重约 %3 条")
                           .arg(plan.affected).arg(plan.rescheduled).arg(plan.failed));
  if (plan.failed) summary->setStyleSheet(QStringLiteral("color:#80531b;"));
  layout->addWidget(summary);
  QStringList lines;
  const auto& notices = scratch.visits.notices;
  for (int i = notices.size() - plan.affected; i < notices.size(); ++i) {
    const auto& n = notices.at(i);
    const auto& b = scratch.bookings[n.oldIndex];
    QString target = QStringLiteral("无合适号源，需自行重约");
    if (n.newIndex >= 0) {
      const auto& next = scratch.bookings[n.newIndex];
      target = QStringLiteral("%1  %2  %3").arg(QString::fromUtf8(next.ticket),
          doctorName(scratch, next.doctor), timeText(next.day, next.slot));
    }
    lines.append(QStringLiteral("%1  %2  →  %3").arg(QString::fromUtf8(b.ticket),
                 patientLabel(scratch, b.patient), target));
  }
  auto* list = new QListWidget(&box);
  list->setStyleSheet(QStringLiteral("QListWidget::item{padding:10px;}"));
  if (lines.isEmpty()) lines << QStringLiteral("此时段没有需要处理的预约。");
  list->addItems(lines);
  layout->addWidget(list, 1);
  layout->addWidget(makeHint(QStringLiteral("确认后将发送站内提醒。原签到会撤销，改约成功的患者需重新签到。")));
  auto* actions = new QDialogButtonBox(&box);
  auto* cancel = actions->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
  auto* confirm = actions->addButton(QStringLiteral("确认停诊"), QDialogButtonBox::AcceptRole);
  confirm->setStyleSheet(QStringLiteral("QPushButton{background:#783638;color:white;border-color:#ae5559;}"));
  confirm->setAutoDefault(false);
  cancel->setDefault(true);
  layout->addWidget(actions);
  connect(actions, &QDialogButtonBox::accepted, &box, &QDialog::accept);
  connect(actions, &QDialogButtonBox::rejected, &box, &QDialog::reject);
  if (box.exec() != QDialog::Accepted) return;

  const auto r = StopClinic::applyAndReschedule(h, doc, day, slot, clock);
  if (!r.valid) {
    notifier().warn(QStringLiteral("预约、签到或排班已经变化，未执行停诊。请再次核对改约方案。"));
    refreshPage();
    return;
  }
  if (r.affected == 0) {
    notifier().ok(QStringLiteral("已停诊：%1 %2%3（该时段本来没有预约，无需通知）")
                      .arg(doctorName(h, selDoctor_), dayText(selDay_), slotText(selSlot_)));
  } else if (r.failed == 0) {
    notifier().ok(QStringLiteral("已停诊：%1 %2%3。%4 位患者已自动改约到其它时段"
                                 "（新凭证见其预约管理）")
                      .arg(doctorName(h, selDoctor_), dayText(selDay_), slotText(selSlot_))
                      .arg(r.rescheduled));
  } else {
    notifier().warn(QStringLiteral("已停诊：%1 %2%3。%4 位自动改约成功，%5 位没找到"
                                   "合适时段，需患者自行重约")
                        .arg(doctorName(h, selDoctor_), dayText(selDay_), slotText(selSlot_))
                        .arg(r.rescheduled)
                        .arg(r.failed));
  }

  // 刷新界面
  onModeChanged(modeCombo_->currentIndex());
}

// 换班保留凭证。原签到撤销，患者收到提醒后按新诊室签到。
void SchedulePage::onShiftClicked() {
  Hospital& h = db();
  if (selDoctor_ < 0) return;

  const int from = selDoctor_;
  const int dept = h.doctors[from].dept;

  // 只列出同科室、同一时段能接收所有受影响预约的医生。
  const int booked = visits_->rowCount();
  const int version = selVersion_;
  QVector<int> cand;
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (i == from || h.doctors[i].dept != dept) continue;
    if (!h.hasSchedule(i, selDay_, selSlot_) || h.scheduleAt(i, selDay_, selSlot_).stopped) continue;
    if (h.remaining(i, selDay_, selSlot_) >= booked) cand.append(i);
  }
  if (cand.isEmpty()) {
    notifier().warn(QStringLiteral("同科室没有能接收全部预约的医生。可先增排班次或核对停诊改约方案。"));
    return;
  }

  QDialog dlg(this);
  dlg.setWindowTitle(QStringLiteral("换班"));
  auto* form = new QFormLayout(&dlg);
  form->addRow(new QLabel(QStringLiteral("当前：%1 · %2%3")
                              .arg(doctorName(h, from), dayText(selDay_), slotText(selSlot_)),
                          &dlg));
  auto* combo = new QComboBox(&dlg);
  for (int c : cand) {
    const int left = h.remaining(c, selDay_, selSlot_);
    combo->addItem(QStringLiteral("%1 %2（%3 · 余号 %4）")
                       .arg(QString::fromUtf8(h.doctors[c].code),
                            QString::fromUtf8(h.doctors[c].name), deptName(h, h.doctors[c].dept))
                       .arg(left),
                   c);
  }
  form->addRow(QStringLiteral("换成："), combo);
  form->addRow(new QLabel(QStringLiteral("原医生该时段将停止接诊。%1 条预约保留凭证并转给新医生。\n患者将收到诊室变更提醒，已签到者需重新签到。")
                              .arg(booked),
                          &dlg));
  auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
  form->addRow(box);
  connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  if (dlg.exec() != QDialog::Accepted) return;

  const int to = combo->currentData().toInt();
  const Shift::ShiftResult r = Shift::transfer(h, from, selDay_, selSlot_, to, version);
  if (r.result != Shift::SHIFT_OK) {
    notifier().error(QString::fromUtf8(Shift::resultText(r.result)));
    refreshPage();
    return;
  }
  notifier().ok(QStringLiteral("换班完成：%1%2 由 %3 改为 %4，%5 条预约已随之转移")
                    .arg(dayText(selDay_), slotText(selSlot_), doctorName(h, from),
                         doctorName(h, to))
                    .arg(r.moved));
  onModeChanged(modeCombo_->currentIndex());
}

void SchedulePage::onResumeClicked() {
  Hospital& h = db();
  if (selDoctor_ < 0) return;

  if (StopClinic::resume(h, selDoctor_, selDay_, selSlot_)) {
    notifier().ok(QStringLiteral("已恢复出诊：%1 %2%3")
                      .arg(doctorName(h, selDoctor_), dayText(selDay_), slotText(selSlot_)));
    onModeChanged(modeCombo_->currentIndex());
  } else {
    notifier().warn(QStringLiteral("该时段本来就不是停诊状态"));
  }
}

}  // namespace qt
