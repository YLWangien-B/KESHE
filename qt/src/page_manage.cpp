/* =============================================================================
 *  page_manage.cpp  —  预约管理页
 * ========================================================================== */
#include "page_manage.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_common.h"
#include "qt_app.h"
#include "qt_role.h"
#include <QInputDialog>

#include "shared_db.h"
#include "service_extra.h"

namespace qt {

ManagePage::ManagePage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);

  layout->addWidget(makePageTitle(QStringLiteral("预约管理")));
  layout->addWidget(makeHint(isPatient()
      ? QStringLiteral("选择预约后可改约、取消、查看路线或前往签到。已完成的就诊可评价一次。")
      : QStringLiteral("选择患者查看预约和历史记录，取消时会退回号源并撤销对应签到。")));

  // ---- 选患者 ----
  auto* row = new QHBoxLayout();
  if (isAdmin()) row->addWidget(new QLabel(QStringLiteral("患者"), this));
  patientCombo_ = new QComboBox(this);
  patientCombo_->setMinimumWidth(220);
  row->addWidget(patientCombo_);
  patientCombo_->setVisible(isAdmin());
  auto patientButton = [&](const QString& text) {
    auto* button = new QPushButton(text, this);
    button->setVisible(isPatient());
    button->setEnabled(false);
    row->addWidget(button);
    return button;
  };
  checkInBtn_ = patientButton(QStringLiteral("前往签到"));
  checkInBtn_->setObjectName(QStringLiteral("primary"));
  routeBtn_ = patientButton(QStringLiteral("就诊路线"));
  moveBtn_ = patientButton(QStringLiteral("改约"));
  connect(moveBtn_, &QPushButton::clicked, this, &ManagePage::onMove);
  connect(checkInBtn_, &QPushButton::clicked, this, [this]() {
    const auto* item = table_->item(table_->currentRow(), 0);
    if (!item) return;
    state().jumpBooking = item->data(Qt::UserRole).toInt();
    if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_QUEUE);
  });
  connect(routeBtn_, &QPushButton::clicked, this, [this]() {
    const auto* item = table_->item(table_->currentRow(), 0);
    if (!item) return;
    if (auto* w = qobject_cast<MainWindow*>(window())) w->showVisitRoute(item->data(Qt::UserRole).toInt());
  });
  row->addSpacing(12);
  cancelBtn_ = new QPushButton(QStringLiteral("取消预约"), this);
  cancelBtn_->setEnabled(false);
  row->addWidget(cancelBtn_);

  // 扩展要求第 3 条：就诊完成后可以评价医生
  rateBtn_ = new QPushButton(QStringLiteral("评价医生"), this);
  rateBtn_->setEnabled(false);
  rateBtn_->setVisible(isPatient());
  rateBtn_->setToolTip(QStringLiteral("只有状态为「已完成」且还没评价过的记录才能评价"));
  row->addWidget(rateBtn_);
  row->addStretch(1);
  layout->addLayout(row);

  // 摘要单独一行放在表格上方 —— 原来它和按钮挤在同一行，
  // 窗口不够宽时会被压成「…记录」+「录。」两行，很难看。
  summary_ = makeHint(QString());
  layout->addWidget(summary_);

  // ---- 记录表 ----
  table_ = new QTableWidget(this);
  setupReadOnlyTable(table_, 0, 7,
                     {QStringLiteral("凭证号"), QStringLiteral("科室 / 医生"),
                      QStringLiteral("就诊时间"), QStringLiteral("就诊地点"),
                      QStringLiteral("状态"), QStringLiteral("该时段余号"),
                      QStringLiteral("评价")},
                     false);  // 不拉伸最后一列，否则「评价」会独占大半张表
  table_->setColumnWidth(0, 92);
  table_->setColumnWidth(1, 200);
  table_->setColumnWidth(2, 92);
  table_->setColumnWidth(3, 230);
  table_->setColumnWidth(4, 110);
  table_->setColumnWidth(5, 100);
  table_->setColumnWidth(6, 92);
  layout->addWidget(table_, 1);
  if (isPatient()) {
    empty_ = new EmptyState(QStringLiteral("还没有预约记录"),
        QStringLiteral("选好医生和时段后，预约凭证会显示在这里。"), QStringLiteral("去预约"), this);
    empty_->setObjectName(QStringLiteral("manageEmpty"));
    layout->addWidget(empty_, 1);
    connect(empty_->action(), &QPushButton::clicked, this, [this]() {
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
    });
  }

  connect(patientCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &ManagePage::onPatientChanged);
  connect(cancelBtn_, &QPushButton::clicked, this, &ManagePage::onCancelClicked);
  connect(table_, &QTableWidget::itemSelectionChanged, this,
          &ManagePage::onTableSelectionChanged);
  // 双击一行也能评价 —— 按钮万一没反应（比如状态没刷新），这条路仍然通
  connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
    if (rateBtn_->isEnabled()) onRateClicked();
  });
  connect(rateBtn_, &QPushButton::clicked, this, &ManagePage::onRateClicked);
}

void ManagePage::refreshPage() {
  Hospital& h = db();
  QtState& st = state();

  const int keep = st.loggedIn ? st.patient : patientCombo_->currentIndex();
  QSignalBlocker block(patientCombo_);
  patientCombo_->clear();
  for (int i = 0; i < h.patients.size(); ++i)
    patientCombo_->addItem(patientLabel(h, i));
  int want = (keep >= 0 && keep < patientCombo_->count()) ? keep : st.patient;
  if (want < 0 || want >= patientCombo_->count()) want = 0;
  patientCombo_->setCurrentIndex(want);
  st.patient = want;
  // 患者端已登录：只能看自己的预约
  if (st.loggedIn) {
    patientCombo_->setCurrentIndex(st.patient);
    patientCombo_->setEnabled(false);
    patientCombo_->setToolTip(QStringLiteral("当前登录患者（不可切换）"));
  }

  fillTable();
}

void ManagePage::showPatient(int patient) {
  if (patient >= 0 && patient < patientCombo_->count()) patientCombo_->setCurrentIndex(patient);
}

void ManagePage::onPatientChanged(int index) {
  if (index < 0) return;
  state().patient = index;
  pendingPatient_ = -1;
  pendingTicket_.clear();
  fillTable();
}

void ManagePage::fillTable() {
  Hospital& h = db();
  const int patient = patientCombo_->currentIndex();

  QVector<int> rows;  // 该患者的预约记录下标
  for (int i = 0; i < h.bookings.size(); ++i)
    if (h.bookings[i].patient == patient) rows.append(i);

  const auto* last = table_->item(table_->currentRow(), 0);
  const int want = state().jumpBooking >= 0 ? state().jumpBooking :
                   (last ? last->data(Qt::UserRole).toInt() : -1);
  state().jumpBooking = -1;
  QSignalBlocker block(table_);
  table_->clearSelection();
  table_->setRowCount(rows.size());
  int booked = 0;
  for (int r = 0; r < rows.size(); ++r) {
    const Booking& b = h.bookings[rows[r]];
    if (b.status == BOOKED) ++booked;

    QString status;
    switch (b.status) {
      case BOOKED: status = QStringLiteral("已预约"); break;
      case FINISHED: status = QStringLiteral("已完成"); break;
      case CANCELLED: status = QStringLiteral("已取消"); break;
      case STOPPED_CANCEL: status = QStringLiteral("因停诊取消"); break;
      case MOVED_BY_PATIENT: status = QStringLiteral("已主动改约"); break;
      case RESCHEDULED: status = QStringLiteral("因停诊改约"); break;
      default: status = QStringLiteral("未知"); break;
    }
    const int left = h.hasSchedule(b.doctor, b.day, b.slot) ? h.remaining(b.doctor, b.day, b.slot) : -1;

    const QStringList cells = {
        QString::fromUtf8(b.ticket),
        deptName(h, h.doctors[b.doctor].dept) + QStringLiteral(" · ") +
            QString::fromUtf8(h.doctors[b.doctor].name),
        timeText(b.day, b.slot),
        roomLabel(h, h.doctors[b.doctor].room),
        status,
        left >= 0 ? QString::number(left) : QStringLiteral("—"),
        // 评价列：已完成才显示评分，没评过显示「待评价」
        (b.status == FINISHED)
            ? (b.rated != 0 ? QStringLiteral("已评价") : QStringLiteral("待评价"))
            : QStringLiteral("—"),
    };
    for (int c = 0; c < cells.size(); ++c) {
      auto* item = new QTableWidgetItem(cells[c]);
      item->setData(Qt::UserRole, rows[r]);  // 记住它在 h.bookings 里的下标
      if (b.status == BOOKED && c == 4) item->setForeground(QColor(0x32, 0x70, 0x4C));
      if (b.status != BOOKED) item->setForeground(QColor(0x55, 0x65, 0x5D));
      table_->setItem(r, c, item);
    }
  }
  table_->resizeRowsToContents();
  // 不再 resizeColumnsToContents：它会把上面显式设好的列宽改回「按内容」，
  // 没数据时所有列都缩到表头宽度，比例反而更乱。

  if (empty_) {
    const bool hasRecords = !rows.isEmpty();
    empty_->setVisible(!hasRecords);
    table_->setVisible(hasRecords);
    summary_->setVisible(hasRecords);
    for (auto* b : {checkInBtn_, routeBtn_, moveBtn_, cancelBtn_, rateBtn_}) b->setVisible(hasRecords);
  }
  if (rows.isEmpty()) {
    summary_->setText(QStringLiteral("%1 目前没有预约记录。")
                          .arg(patientName(h, patient)));
  } else {
    summary_->setText(QStringLiteral("共 %1 条记录，其中「已预约」%2 条").arg(rows.size()).arg(booked));
  }
  const int target = rows.indexOf(want);
  table_->setCurrentCell(target, 0);
  if (target >= 0) table_->selectRow(target);
  cancelBtn_->setEnabled(false);
  rateBtn_->setEnabled(false);
  pendingPatient_ = -1;
  pendingTicket_.clear();
  onTableSelectionChanged();
}

void ManagePage::onTableSelectionChanged() {
  moveBtn_->setEnabled(false);
  checkInBtn_->setEnabled(false);
  routeBtn_->setEnabled(false);
  const int row = table_->currentRow();
  if (row < 0 || table_->selectedItems().isEmpty()) {
    cancelBtn_->setEnabled(false);
    rateBtn_->setEnabled(false);   // 没有选中行时评价按钮也必须禁用，
                                   // 否则会留着上一次的可用状态，点了却没反应
    return;
  }
  QTableWidgetItem* item = table_->item(row, 0);
  if (!item) return;
  pendingTicket_ = item->text();
  pendingPatient_ = patientCombo_->currentIndex();
  // 只有「已预约」的才能取消
  QTableWidgetItem* status = table_->item(row, 4);
  cancelBtn_->setEnabled(status && status->text() == QStringLiteral("已预约"));
  const int index = item->data(Qt::UserRole).toInt();
  if (cancelBtn_->isEnabled() && index >= 0 && index < db().bookings.size()) {
    const Booking& b = db().bookings[index];
    moveBtn_->setEnabled(!db().visits.checkedIn[index]);
    checkInBtn_->setEnabled(true);
    checkInBtn_->setText(db().visits.checkedIn[index] ? QStringLiteral("查看候诊") : QStringLiteral("前往签到"));
    routeBtn_->setEnabled(db().doctors[b.doctor].room >= 0);
  }
  // 只有「已完成」且还没评过的才能评价
  QTableWidgetItem* rateItem = table_->item(row, 6);
  rateBtn_->setEnabled(isPatient() && status && status->text() == QStringLiteral("已完成") && rateItem &&
                       rateItem->text() == QStringLiteral("待评价"));
}

void ManagePage::onMove() {
  const auto* item = table_->item(table_->currentRow(), 0);
  if (!item || !isPatient()) return;
  const int index = item->data(Qt::UserRole).toInt();
  auto& h = db();
  if (index < 0 || index >= h.bookings.size()) return;
  const Booking b = h.bookings[index];
  if (b.patient != state().patient || b.status != BOOKED) { refreshPage(); return; }
  const int dept = h.doctors[b.doctor].dept;
  BookingOps::Choice options[kMaxDoctor * kMaxDay * 2];
  const int count = BookingOps::choices(h, b.patient, dept, options, kMaxDoctor * kMaxDay * 2, index);
  if (count == 0) {
    QMessageBox::information(this, QStringLiteral("改约"), QStringLiteral("暂时没有可改约的同科室号源，原预约已保留。"));
    return;
  }
  QStringList names;
  for (int i = 0; i < count; ++i) {
    const auto& c = options[i];
    names << QStringLiteral("%1    %2    余 %3 号    %4")
        .arg(timeText(c.day, c.slot), doctorLabel(h, c.doctor))
        .arg(h.remaining(c.doctor, c.day, c.slot)).arg(roomLabel(h, h.doctors[c.doctor].room));
  }
  bool ok = false;
  const QString selected = QInputDialog::getItem(this, QStringLiteral("同科室改约"),
      QStringLiteral("原预约 %1    %2    %3    %4\n请选择新号源。确认成功后将释放原号并生成新凭证。")
          .arg(QString::fromUtf8(b.ticket), deptName(h, dept), doctorName(h, b.doctor), timeText(b.day, b.slot)),
      names, 0, false, &ok);
  const int pos = names.indexOf(selected);
  if (!ok || pos < 0) return;
  const auto& c = options[pos];
  const auto result = BookingOps::create(h, b.patient, c.doctor, c.day, c.slot, index, b.doctor);
  if (result.result == BookingOps::OK) {
    state().jumpBooking = result.index;
    QMessageBox::information(this, QStringLiteral("改约成功"),
        QStringLiteral("新凭证 %1\n%2").arg(QString::fromUtf8(result.booking.ticket), selected.section(QStringLiteral("    余"), 0, 0) +
            QStringLiteral("    ") + roomLabel(h, h.doctors[c.doctor].room)));
  } else {
    QMessageBox::warning(this, QStringLiteral("未完成改约"), QString::fromUtf8(BookingOps::errorText(result.result)));
  }
  refreshPage();
}

void ManagePage::onCancelClicked() {
  if (pendingTicket_.isEmpty()) return;
  Hospital& h = db();
  QtState& st = state();
  if (pendingPatient_ < 0) return;

  // 找到这条记录，把关键信息摆出来让用户确认（避免点错）
  const Booking* target = nullptr;
  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.patient == pendingPatient_ && pendingTicket_ == QString::fromUtf8(b.ticket)) {
      target = &b;
      break;
    }
  }
  if (!target) {
    notifier().error(QStringLiteral("没有找到凭证号 %1").arg(pendingTicket_));
    return;
  }

  const QString detail =
      QStringLiteral("确定要取消预约 <b>%1</b> 吗？<br><br>"
                     "患者：%2<br>医生：%3 %4（%5）<br>时间：%6<br>地点：%7<br><br>"
                     "取消后退回号源，如已签到将一并退出该次候诊。")
          .arg(pendingTicket_, patientLabel(h, target->patient),
               QString::fromUtf8(h.doctors[target->doctor].code),
               QString::fromUtf8(h.doctors[target->doctor].name),
               QString::fromUtf8(h.doctors[target->doctor].title), timeText(target->day, target->slot),
               roomName(h, h.doctors[target->doctor].room));

  const auto ret = QMessageBox::question(this, QStringLiteral("确认取消预约"), detail,
                                         QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (ret != QMessageBox::Yes) return;

  if (cancelBooking(pendingPatient_, pendingTicket_)) {
    // 界面层状态：这个患者就是当前选中的
    st.patient = pendingPatient_;
    fillTable();
  }
}

// 取消一条预约：退回号源 + 递增版本号 + 改状态。
// 定位用「患者 + 凭证号」这一对，不用当前选中患者：
// 否则用户中途换了患者，取消的就不是他当初点的那一条了。
bool ManagePage::cancelBooking(int patient, const QString& ticket) {
  Hospital& h = db();
  const QByteArray ticketUtf8 = ticket.toUtf8();

  const auto r = BookingOps::cancel(h, patient, ticketUtf8.constData());
  if (r.result == BookingOps::OK) {
    notifier().ok(QStringLiteral("预约 %1 已取消，该时段剩余 %2 个号").arg(ticket).arg(r.left));
    return true;
  }
  notifier().warn(QString::fromUtf8(BookingOps::errorText(r.result)));
  return false;
}

// 扩展要求第 3 条：对已完成的就诊评价医生。
// 评分写进 Doctor 的 rankSum / rankCount，导诊与预约页会读到它。
void ManagePage::onRateClicked() {
  Hospital& h = db();
  const int row = table_->currentRow();
  if (row < 0) {
    notifier().warn(QStringLiteral("请先在表格里选中一条记录，再点「评价选中的就诊」"));
    return;
  }

  QTableWidgetItem* ticketItem = table_->item(row, 0);
  if (ticketItem == nullptr) {
    notifier().warn(QStringLiteral("这一行没有数据，请重新选择"));
    return;
  }

  // 第 0 列里用 UserRole 记了预约在 h.bookings 里的下标
  const int bookingIndex = ticketItem->data(Qt::UserRole).toInt();
  if (bookingIndex < 0 || bookingIndex >= h.bookings.size()) {
    notifier().error(QStringLiteral("内部错误：这一行没有关联到预约记录（下标 %1）")
                         .arg(bookingIndex));
    return;
  }

  // 点之前自己再判一次，别指望按钮状态一定是准的
  const Booking& bk = h.bookings[bookingIndex];
  if (bk.status != FINISHED) {
    notifier().warn(QStringLiteral("「%1」还不是「已完成」状态，暂时不能评价。\n"
                                   "需要医生在管理端「候诊队列」里点「就诊完成」。")
                        .arg(QString::fromUtf8(bk.ticket)));
    return;
  }
  if (bk.rated != 0) {
    notifier().info(QStringLiteral("「%1」已经评价过了，同一次就诊只能评一次")
                        .arg(QString::fromUtf8(bk.ticket)));
    return;
  }
  const QString doctorText = QString::fromUtf8(h.doctors[bk.doctor].name) +
                             QStringLiteral("（") +
                             QString::fromUtf8(h.doctors[bk.doctor].title) + QStringLiteral("）");

  bool ok = false;
  const int stars = QInputDialog::getInt(
      this, QStringLiteral("评价医生"),
      QStringLiteral("给 %1 的就诊打几分？\n\n（1 分很不满意，5 分非常满意）").arg(doctorText), 5,
      Rating::kMinStars, Rating::kMaxStars, 1, &ok);
  if (!ok) return;

  if (!Rating::submit(h, bookingIndex, stars)) {
    notifier().warn(QStringLiteral("评价失败：该记录不是「已完成」状态，或已经评价过了"));
    return;
  }
  char buf[64];
  Rating::text(h.doctors[bk.doctor], buf, sizeof(buf));
  notifier().ok(QStringLiteral("已评价 %1：%2 分。该医生当前评分 %3")
                    .arg(doctorText)
                    .arg(stars)
                    .arg(QString::fromUtf8(buf)));
  fillTable();
}

}  // namespace qt
