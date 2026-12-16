/* =============================================================================
 *  page_queue.cpp  —  候诊队列
 *
 *  队列用环形队列实现，四个动作全部走 service_queue.h 的 Queue 类。
 *
 *  管理端选择任意医生，医生端仅显示当前医生的队列。
 *    管理端 = 完整队列管理（选患者、选医生、签到、叫号、过号、完成）
 *    患者端 = 「我的候诊」卡片（只看自己的预约与排队状态，只有一个签到按钮）
 * ========================================================================== */
#include "page_queue.h"

#include <QComboBox>
#include <QInputDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "qt_role.h"
#include "service_queue.h"

namespace qt {

namespace {
// 在该医生的队伍里找患者的排队记录；找不到返回 nullptr
const Waiting* findWaiting(const Hospital& h, int patient, int doctor) {
  for (int i = 0; i < h.waiting.size(); ++i) {
    const Waiting& w = h.waiting.at(i);
    if (w.patient == patient && w.doctor == doctor) return &w;
  }
  return nullptr;
}
}  // namespace

// =============================================================================
//  构造
// =============================================================================
QueuePage::QueuePage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);

  layout->addWidget(makePageTitle(isDoctor() ? QStringLiteral("接诊队列")
                                            : QStringLiteral("候诊队列")));

  if (!isPatient()) {
    // ---------------------------------------------------------------------
    //  管理端：完整队列管理
    // ---------------------------------------------------------------------
    if (isDoctor()) {
      clinic_ = makeHint(QString());
      clinic_->setTextFormat(Qt::PlainText);
      layout->addWidget(clinic_);
    }
    summary_ = makeHint(QString());
    if (isDoctor()) {
      summary_->setMargin(12);
      summary_->setStyleSheet(QStringLiteral(
          "background:#e9f0e9; border:1px solid #d7e3d9; border-radius:6px; color:#2c4839; font-size:15px;"));
      layout->addWidget(summary_);
    } else {
      layout->addWidget(makeHint(QStringLiteral(
          "叫号后可完成就诊或记录过号，连续两次过号将重新排到队尾。")));
    }

    // 这里**不放患者下拉框**：这一页是"医生看自己的候诊队伍"，
    // 到底谁在队伍里由队列表本身说明；需要替某个患者签到时，
    // 点「患者签到…」会弹出候选列表（只列该医生名下已预约未签到的人）。
    auto* row = new QHBoxLayout();
    row->setSpacing(8);
    if (isAdmin()) {
      row->addWidget(new QLabel(QStringLiteral("医生："), this));
      doctorCombo_ = new QComboBox(this);
      doctorCombo_->setMinimumWidth(200);
      row->addWidget(doctorCombo_);
      connect(doctorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              &QueuePage::onDoctorChanged);
    }

    staffCheckIn_ = new QPushButton(QStringLiteral("患者签到…"), this);
    row->addWidget(staffCheckIn_);
    callBtn_ = new QPushButton(QStringLiteral("叫下一位"), this);
    callBtn_->setObjectName(QStringLiteral("primary"));
    row->addWidget(callBtn_);
    passBtn_ = new QPushButton(QStringLiteral("过号处理"), this);
    passBtn_->setToolTip(QStringLiteral("连续两次过号后，患者重新排到队尾"));
    row->addWidget(passBtn_);
    finishBtn_ = new QPushButton(QStringLiteral("就诊完成"), this);
    if (isDoctor()) finishBtn_->setObjectName(QStringLiteral("primary"));
    row->addWidget(finishBtn_);

    row->addStretch(1);
    layout->addLayout(row);

    if (isAdmin()) layout->addWidget(summary_);

    table_ = new QTableWidget(this);
    table_->setObjectName(QStringLiteral("staffQueue"));
    setupReadOnlyTable(table_, 0, 6,
                       {QStringLiteral("排队号"), QStringLiteral("患者"), QStringLiteral("状态"),
                        QStringLiteral("已叫号"), QStringLiteral("前面还有"),
                        QStringLiteral("排到次序")});
    table_->setColumnWidth(0, 80);
    table_->setColumnWidth(1, 160);
    table_->setColumnWidth(2, 200);
    table_->setColumnWidth(3, 90);
    table_->setColumnWidth(4, 100);
    table_->setColumnWidth(5, 100);
    if (isDoctor()) {
      table_->horizontalHeader()->setStretchLastSection(false);
      table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    }
    layout->addWidget(table_, 1);

    connect(staffCheckIn_, &QPushButton::clicked, this, &QueuePage::onCheckIn);
    connect(callBtn_, &QPushButton::clicked, this, &QueuePage::onCallNext);
    connect(passBtn_, &QPushButton::clicked, this, &QueuePage::onPass);
    connect(finishBtn_, &QPushButton::clicked, this, &QueuePage::onFinish);
    return;
  }

  // -------------------------------------------------------------------------
  //  患者端：只有「我的候诊」卡片
  // -------------------------------------------------------------------------
  layout->addWidget(makeHint(QStringLiteral("到院后，用预约凭证签到并查看排队进度。")));
  empty_ = new EmptyState(QStringLiteral("还没有待就诊预约"),
      QStringLiteral("完成预约后，到院时可在这里签到、查看排队号和叫号进度。"),
      QStringLiteral("去预约"), this);
  empty_->setObjectName(QStringLiteral("queueEmpty"));
  layout->addWidget(empty_, 1);
  connect(empty_->action(), &QPushButton::clicked, this, [this]() {
    if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
  });

  // ---- 卡片 1：我的预约 ----
  auto* myBox = myBox_ = new QGroupBox(QStringLiteral("我的预约"), this);
  auto* myLayout = new QVBoxLayout(myBox);
  myTable_ = new QTableWidget(myBox);
  myTable_->setObjectName(QStringLiteral("patientQueueTickets"));
  setupReadOnlyTable(myTable_, 0, 5,
                     {QStringLiteral("凭证号"), QStringLiteral("科室 / 医生"),
                      QStringLiteral("就诊时间"), QStringLiteral("就诊地点"),
                      QStringLiteral("排队状态")},
                     false);
  myTable_->setColumnWidth(0, 100);
  myTable_->setColumnWidth(1, 240);
  myTable_->setColumnWidth(2, 120);
  myTable_->setColumnWidth(3, 260);
  myTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
  myLayout->addWidget(myTable_, 1);

  auto* btnRow = new QHBoxLayout();
  inBtn_ = new QPushButton(QStringLiteral("签到排队"), myBox);
  inBtn_->setDefault(true);
  inBtn_->setObjectName(QStringLiteral("primary"));
  inBtn_->setMinimumWidth(130);
  btnRow->addWidget(inBtn_);
  btnRow->addStretch(1);
  myLayout->addLayout(btnRow);
  layout->addWidget(myBox, 1);

  // ---- 卡片 2：我的候诊状态 ----
  auto* statusBox = statusBox_ = new QGroupBox(QStringLiteral("我的候诊状态"), this);
  auto* statusLayout = new QVBoxLayout(statusBox);
  queueStatus_ = new QLabel(statusBox);
  queueStatus_->setTextFormat(Qt::RichText);
  queueStatus_->setWordWrap(true);
  queueStatus_->setMinimumHeight(72);
  queueStatus_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  statusLayout->addWidget(queueStatus_);
  layout->addWidget(statusBox);

  connect(inBtn_, &QPushButton::clicked, this, &QueuePage::onCheckIn);
  connect(myTable_, &QTableWidget::currentCellChanged, this, &QueuePage::onMyBookingClicked);
}

// =============================================================================
//  刷新
// =============================================================================
void QueuePage::refreshPage() {
  if (isPatient()) {
    fillMyBookings();
    updateMyQueueStatus();
    return;
  }

  if (isAdmin()) rebuildDoctorCombo();
  fillQueueTable();
}

// =============================================================================
//  管理端：该医生的队伍
// =============================================================================
// 医生下拉框：列出全部医生。这一页不需要先选患者 ——
// 选医生就能看该医生的候诊队伍并叫号；替患者签到时再单独选人。
void QueuePage::rebuildDoctorCombo() {
  shared::Lock lock;
  Hospital& h = db();
  QtState& st = state();
  const int keepD = st.doctor;
  QSignalBlocker b(doctorCombo_);
  doctorCombo_->clear();
  auto addOne = [&](int d) {
    doctorCombo_->addItem(QStringLiteral("%1  %2（%3）")
                              .arg(QString::fromUtf8(h.doctors[d].code),
                                   QString::fromUtf8(h.doctors[d].name),
                                   deptName(h, h.doctors[d].dept)),
                          d);  // 存真实医生下标
  };
  for (int i = 0; i < h.doctors.size(); ++i) addOne(i);

  // 恢复选中：按真实医生下标找，不能用位置
  int target = 0;
  for (int k = 0; k < doctorCombo_->count(); ++k)
    if (doctorCombo_->itemData(k).toInt() == keepD) target = k;
  if (doctorCombo_->count() > 0) doctorCombo_->setCurrentIndex(target);
  st.doctor = doctorCombo_->count() > 0 ? doctorCombo_->currentData().toInt() : 0;
}

void QueuePage::onDoctorChanged(int) {
  if (!doctorCombo_) return;
  if (doctorCombo_->count() > 0) state().doctor = doctorCombo_->currentData().toInt();
  fillQueueTable();
}

int QueuePage::queueDoctor(const Hospital& h) const {
  if (isDoctor()) return staffDoctorId(h);
  if (!doctorCombo_ || doctorCombo_->count() == 0) return -1;
  const int doctor = doctorCombo_->currentData().toInt();
  return doctor >= 0 && doctor < h.doctors.size() ? doctor : -1;
}

void QueuePage::fillQueueTable() {
  shared::Lock lock;
  const Hospital& h = db();
  const int doctor = queueDoctor(h);
  if (clinic_) {
    clinic_->setText(doctor < 0 ? QStringLiteral("当前医生编号不可用，请向管理端核对。")
        : QStringLiteral("%1  ·  %2  ·  %3")
              .arg(doctorLabel(h, doctor), deptName(h, h.doctors[doctor].dept),
                   roomLabel(h, h.doctors[doctor].room)));
  }
  staffCheckIn_->setEnabled(doctor >= 0);
  QVector<int> order;
  for (int i = 0; i < h.waiting.size(); ++i)
    if (doctor >= 0 && h.waiting.at(i).doctor == doctor) order.append(i);

  const bool called = !order.isEmpty() && h.waiting.at(order.first()).calledCount > 0;
  callBtn_->setEnabled(!order.isEmpty() && !called);
  passBtn_->setEnabled(called);
  finishBtn_->setEnabled(called);
  table_->setRowCount(order.size());
  for (int r = 0; r < order.size(); ++r) {
    const Waiting& w = h.waiting.at(order[r]);
    const int callCount = w.calledCount;
    QString status;
    QColor color(0x5B, 0x68, 0x5F);
    if (callCount == 0) {
      status = QStringLiteral("等待中");
    } else if (callCount == 1) {
      status = QStringLiteral("已叫号，请进诊室");
      color = QColor(0x32, 0x70, 0x4C);
    } else {
      status = QStringLiteral("已过号 %1 次，再叫不到就重新排队").arg(callCount - 1);
      color = QColor(0x80, 0x53, 0x1B);
    }
    const QStringList cells = {
        QString::number(w.queueNo),
        isAdmin() ? patientLabel(h, w.patient) : patientName(h, w.patient),
        status,
        QString::number(callCount),
        QString::number(Queue::waitingAhead(h, w.patient, doctor)),
        QStringLiteral("第 %1 位").arg(Queue::positionOf(h, w.patient, doctor)),
    };
    for (int c = 0; c < cells.size(); ++c) {
      auto* item = new QTableWidgetItem(cells[c]);
      if (c != 1) item->setTextAlignment(Qt::AlignCenter);
      if (c == 2) item->setForeground(color);
      item->setData(Qt::UserRole, w.patient);
      table_->setItem(r, c, item);
    }
  }
  table_->resizeRowsToContents();

  if (called) table_->selectRow(0);
  else table_->clearSelection();
  const QString head = order.isEmpty() ? QStringLiteral("暂无人候诊") :
      QStringLiteral("%1 %2 号 · %3").arg(called ? QStringLiteral("已叫到") : QStringLiteral("下一位"))
          .arg(h.waiting.at(order.first()).queueNo)
          .arg(patientName(h, h.waiting.at(order.first()).patient).toHtmlEscaped());
  QString summary = QStringLiteral("<b style='color:#2d644e'>%1</b>　 本诊室 %2 人")
                        .arg(head).arg(order.size());
  if (isAdmin()) summary += QStringLiteral("　/　全院 %1 人").arg(h.waiting.size());
  summary_->setText(summary);
}

// =============================================================================
//  患者端：我的预约（含排队状态）
// =============================================================================
void QueuePage::fillMyBookings() {
  shared::Lock lock;
  Hospital& h = db();
  const int patient = state().patient;
  // 只列「已预约」和「已完成」的（取消/作废的不再出现在候诊视角里）
  QVector<int> rows;
  bool hasActive = false;
  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.patient != patient) continue;
    if (b.status != BOOKED && b.status != FINISHED) continue;
    hasActive |= b.status == BOOKED;
    rows.append(i);
  }

  empty_->setVisible(!hasActive);
  myBox_->setTitle(hasActive ? QStringLiteral("我的预约") : QStringLiteral("已完成的就诊"));
  myBox_->setVisible(!rows.isEmpty());
  statusBox_->setVisible(hasActive);
  inBtn_->setVisible(hasActive);

  const auto* old = myTable_->item(myTable_->currentRow(), 0);
  const bool activeSelection = old && old->data(Qt::UserRole + 2).toInt() == BOOKED;
  const bool manualJump = state().jumpBooking >= 0;
  const int keep = manualJump ? state().jumpBooking :
                   (old ? old->data(Qt::UserRole).toInt() : -1);
  state().jumpBooking = -1;
  const QSignalBlocker block(myTable_);
  myTable_->setRowCount(rows.size());
  for (int r = 0; r < rows.size(); ++r) {
    const Booking& b = h.bookings[rows[r]];

    QString queueText;
    QColor queueColor(0x55, 0x65, 0x5D);
    const Waiting* w = h.visits.checkedIn[rows[r]] ? findWaiting(h, patient, b.doctor) : nullptr;
    if (b.status == FINISHED) {
      queueText = QStringLiteral("已完成");
      queueColor = QColor(0x32, 0x70, 0x4C);
    } else if (w != nullptr) {
      if (w->calledCount == 0) {
        queueText = QStringLiteral("已签到 · 排队号 %1 · 前面 %2 人")
                        .arg(w->queueNo)
                        .arg(Queue::waitingAhead(h, patient, b.doctor));
        queueColor = QColor(0x32, 0x70, 0x4C);
      } else {
        queueText = QStringLiteral("已叫号 · 请进诊室（排队号 %1）").arg(w->queueNo);
        queueColor = QColor(0x80, 0x53, 0x1B);
      }
    } else {
      queueText = QStringLiteral("未签到");
    }

    const QStringList cells = {
        QString::fromUtf8(b.ticket),
        QStringLiteral("%1 %2").arg(deptName(h, h.doctors[b.doctor].dept),
                                    QString::fromUtf8(h.doctors[b.doctor].name)),
        QStringLiteral("%1 %2").arg(dayText(b.day), slotText(b.slot)),
        roomLabel(h, h.doctors[b.doctor].room),
        queueText,
    };
    for (int c = 0; c < cells.size(); ++c) {
      auto* item = new QTableWidgetItem(cells[c]);
      if (c == 2 || c == 4) item->setTextAlignment(Qt::AlignCenter);
      if (c == 4) item->setForeground(queueColor);
      item->setData(Qt::UserRole, rows[r]);
      item->setData(Qt::UserRole + 1, b.doctor);
      item->setData(Qt::UserRole + 2, b.status);
      myTable_->setItem(r, c, item);
    }
  }
  myTable_->resizeRowsToContents();
  int target = rows.indexOf(keep);
  if (hasActive && target >= 0 && !manualJump && activeSelection && h.bookings[keep].status == FINISHED)
    target = -1;
  if (target < 0) target = rows.indexOf(nextVisit(h, patient).booking);
  myTable_->setCurrentCell(target, 0);
}

// 下方「我的候诊状态」卡片
void QueuePage::updateMyQueueStatus() {
  shared::Lock lock;
  Hospital& h = db();
  const int patient = state().patient;
  const int row = myTable_->currentRow();
  if (patient < 0 || row < 0) {
    queueStatus_->setText(QStringLiteral(
        "<span style='color:#54665c;'>选中上面的一条预约，再点「签到排队」。</span>"));
    inBtn_->setEnabled(false);
    return;
  }

  const auto* item = myTable_->item(row, 0);
  if (!item) return;
  const int index = item->data(Qt::UserRole).toInt();
  if (index < 0 || index >= h.bookings.size()) { inBtn_->setEnabled(false); return; }
  const Booking& b = h.bookings[index];
  if (b.patient != patient || (b.status != BOOKED && b.status != FINISHED)) {
    inBtn_->setEnabled(false);
    return;
  }
  const Doctor& d = h.doctors[b.doctor];

  if (b.status == FINISHED) {
    queueStatus_->setText(QStringLiteral(
        "<span style='color:#32704c;'>这次就诊已完成。</span><br>"
        "可以到「预约管理」里给 %1 医生评价。")
                              .arg(QString::fromUtf8(d.name)));
    inBtn_->setEnabled(false);
    return;
  }

  const Waiting* w = findWaiting(h, patient, b.doctor);
  if (w && !h.visits.checkedIn[index]) {
    queueStatus_->setText(QStringLiteral("您已用另一张凭证在该医生处签到，请先完成该次就诊。"));
    inBtn_->setEnabled(false);
    return;
  }
  if (w == nullptr) {
    queueStatus_->setText(
        QStringLiteral("<b>还没签到。</b><br>%1 %2 · %3 %4<br>"
                       "点「签到排队」进入 %5 的候诊队列。")
            .arg(QString::fromUtf8(b.ticket), QStringLiteral("%1 %2")
                                                  .arg(deptName(h, d.dept),
                                                       QString::fromUtf8(d.name)),
                 dayText(b.day), slotText(b.slot))
            .arg(QString::fromUtf8(d.name)));
    inBtn_->setEnabled(true);
    return;
  }

  const int ahead = Queue::waitingAhead(h, patient, b.doctor);
  const int pos = Queue::positionOf(h, patient, b.doctor);
  if (w->calledCount == 0) {
    queueStatus_->setText(
        QStringLiteral("<span style='color:#32704c;'><b>已签到</b></span> · "
                       "排队号 <b>%1</b> · 前面还有 <b>%2</b> 人（第 %3 位）<br>"
                       "医生：%4 · %5<br>请在候诊区等候，叫到名字再进诊室。")
            .arg(w->queueNo)
            .arg(ahead)
            .arg(pos)
            .arg(QString::fromUtf8(d.name), roomName(h, d.room)));
  } else {
    queueStatus_->setText(
        QStringLiteral("<span style='color:#80531b;'><b>已经叫到你了！</b></span> · "
                       "排队号 <b>%1</b>（第 %2 位）<br>"
                       "请立刻到 %3 找 %4 医生。")
            .arg(w->queueNo)
            .arg(pos)
            .arg(roomName(h, d.room), QString::fromUtf8(d.name)));
  }
  inBtn_->setEnabled(false);  // 已签到，不能再签一次
}

void QueuePage::onMyBookingClicked(int row, int) {
  Q_UNUSED(row);
  updateMyQueueStatus();
}

// =============================================================================
//  签到（两端共用入口，患者端按选中的预约取医生）
// =============================================================================
void QueuePage::onCheckIn() {
  Hospital& h = db();

  int patient = -1;
  int doctor = -1;
  int booking = -1;

  if (!isPatient()) {
    QStringList items;
    QVector<int> candidates;
    QVector<int> patients;
    QString clinician;
    {
      shared::Lock lock;
      doctor = queueDoctor(h);
      if (doctor >= 0) {
        clinician = doctorName(h, doctor);
        for (int i = 0; i < h.bookings.size(); ++i) {
          const Booking& b = h.bookings[i];
          if (b.doctor != doctor || b.status != BOOKED) continue;
          if (Queue::isWaiting(h, b.patient, doctor)) continue;
          candidates.append(i);
          patients.append(b.patient);
          items << QStringLiteral("%1 · %2 · %3")
                       .arg(QString::fromUtf8(b.ticket), patientName(h, b.patient),
                            timeText(b.day, b.slot));
        }
      }
    }
    if (doctor < 0) {
      notifier().warn(QStringLiteral("当前没有可操作的医生队列"));
      return;
    }
    if (candidates.isEmpty()) {
      notifier().warn(QStringLiteral("%1 名下没有待签到的预约").arg(clinician));
      return;
    }
    bool ok = false;
    const QString chosen = QInputDialog::getItem(
        this, QStringLiteral("患者签到"), QStringLiteral("选择 %1 名下的待签到预约").arg(clinician),
        items, 0, false, &ok);
    if (!ok) return;
    const int pos = items.indexOf(chosen);
    if (pos < 0) return;
    booking = candidates[pos];
    patient = patients[pos];
  } else {
    // 患者端：用当前选中的那条预约的医生
    patient = state().patient;
    const auto* item = myTable_->item(myTable_->currentRow(), 0);
    if (!item) {
      notifier().warn(QStringLiteral("请先选择一条预约"));
      return;
    }
    booking = item->data(Qt::UserRole).toInt();
    doctor = item->data(Qt::UserRole + 1).toInt();
  }

  shared::Lock lock;
  if (doctor < 0 || patient < 0 || booking < 0 ||
      (isDoctor() && doctor != queueDoctor(h))) return;
  const QueueResult r = Queue::checkIn(h, patient, doctor, booking);
  if (r == QUEUE_BAD_TICKET) {
    notifier().warn(QStringLiteral("该预约已变更，请确认最新凭证后重新签到"));
    refreshPage();
    return;
  }
  switch (r) {
    case QUEUE_OK:
      notifier().ok(QStringLiteral("签到成功：%1 → %2，排队号 %3（前面 %4 人）")
                        .arg(patientName(db(), patient), doctorName(db(), doctor))
                        .arg(Queue::queueNoOf(db(), patient, doctor))
                        .arg(Queue::waitingAhead(db(), patient, doctor)));
      break;
    case QUEUE_DUP:
      notifier().warn(QStringLiteral("%1 已经在 %2 的队列里了（当前第 %3 位）")
                          .arg(patientName(db(), patient), doctorName(db(), doctor))
                          .arg(Queue::positionOf(db(), patient, doctor)));
      break;
    case QUEUE_FULL:
      notifier().error(QStringLiteral("候诊队列已满（容量 %1），请稍后再签到").arg(kMaxWaiting));
      break;
    default:
      notifier().error(QStringLiteral("签到失败"));
      break;
  }

  refreshPage();
}

// =============================================================================
//  管理端：叫号 / 过号 / 就诊完成
// =============================================================================
void QueuePage::onCallNext() {
  Hospital& h = db();
  shared::Lock lock;
  const int doctor = queueDoctor(h);
  if (doctor < 0) return;

  int patient = -1;
  const QueueResult r = Queue::callNext(h, doctor, patient);
  switch (r) {
    case QUEUE_OK:
      notifier().ok(QStringLiteral("叫号：%1 到 %2 就诊（排队号 %3）")
                        .arg(patientName(h, patient), doctorName(h, doctor))
                        .arg(Queue::queueNoOf(h, patient, doctor)));
      break;
    case QUEUE_FIRST_CALLED:
      notifier().warn(QStringLiteral("队首的人已被叫号还未处理完，不能越过他叫下一位。\n"
                                     "请先「过号处理」或「就诊完成」。"));
      break;
    case QUEUE_EMPTY:
      notifier().info(QStringLiteral("%1 的候诊队列为空").arg(doctorName(h, doctor)));
      break;
    default:
      notifier().error(QStringLiteral("叫号失败"));
      break;
  }
  fillQueueTable();
}

// 只处理屏幕上已经叫到的队首。另一端刚有操作时，不把点击应用到下一位。
int QueuePage::selectedQueuePatient(int doctor) const {
  const auto* item = table_->item(0, 0);
  if (!item) return -1;
  const int shown = item->data(Qt::UserRole).toInt();
  const auto& h = db();
  for (int i = 0; i < h.waiting.size(); ++i) {
    const Waiting& w = h.waiting.at(i);
    if (w.doctor == doctor)
      return w.patient == shown && w.calledCount > 0 && w.queueNo == item->text().toInt() ? shown : -1;
  }
  return -1;
}

void QueuePage::onPass() {
  Hospital& h = db();
  shared::Lock lock;
  const int doctor = queueDoctor(h);
  if (doctor < 0) return;
  const int patient = selectedQueuePatient(doctor);
  if (patient < 0) {
    notifier().warn(QStringLiteral("请先在队列表里选中一位患者，或先叫号"));
    return;
  }
  if (Queue::pass(h, patient, doctor))
    notifier().info(QStringLiteral("%1 已过号 %2 次，重新排到队尾（新的排队号 %3）")
                        .arg(patientName(h, patient))
                        .arg(kMaxPass)
                        .arg(Queue::queueNoOf(h, patient, doctor)));
  else
    notifier().warn(QStringLiteral("%1 记一次过号（还没到 %2 次）")
                        .arg(patientName(h, patient))
                        .arg(kMaxPass));
  fillQueueTable();
}

void QueuePage::onFinish() {
  Hospital& h = db();
  shared::Lock lock;
  const int doctor = queueDoctor(h);
  if (doctor < 0) return;
  const int patient = selectedQueuePatient(doctor);
  if (patient < 0) {
    notifier().warn(QStringLiteral("请先在队列表里选中一位患者，或先叫号"));
    return;
  }

  const QueueResult r = Queue::finish(h, patient, doctor);
  if (r == QUEUE_OK) {
    notifier().ok(QStringLiteral("就诊完成：%1 已离开 %2 的队列，对应预约标记为「已完成」")
                      .arg(patientName(h, patient), doctorName(h, doctor)));
  } else {
    notifier().warn(QStringLiteral("该患者不在 %1 的队列里").arg(doctorName(h, doctor)));
  }
  fillQueueTable();
}

}  // namespace qt
