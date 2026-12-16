/* =============================================================================
 *  page_booking.cpp  —  在线预约页
 *
 *  预约成功的处理（与字符界面同一套业务逻辑）：
 *      检查停诊 → 检查余量 → 扣减 booked → 递增版本号 → 生成凭证 → 写入预约表
 *  这几步中间不让出执行权，所以这一段是原子的（没有超卖）。
 * ========================================================================== */
#include "page_booking.h"

#include <cstdio>
#include <cstring>

#include <QComboBox>
#include <QFrame>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "shared_db.h"
#include "service_extra.h"

namespace qt {

BookingPage::BookingPage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);

  layout->setContentsMargins(20, 14, 20, 12);
  layout->setSpacing(12);
  auto* row = new QHBoxLayout();
  row->addWidget(makePageTitle(QStringLiteral("在线预约")));
  row->addStretch();
  row->addWidget(new QLabel(QStringLiteral("科室："), this));
  deptFilterCombo_ = new QComboBox(this);
  deptFilterCombo_->setMinimumWidth(150);
  row->addWidget(deptFilterCombo_);

  row->addWidget(new QLabel(QStringLiteral("医生："), this));
  doctorCombo_ = new QComboBox(this);
  doctorCombo_->setPlaceholderText(QStringLiteral("暂无医生"));
  doctorCombo_->setMinimumWidth(300);
  row->addWidget(doctorCombo_);
  layout->addLayout(row);

  auto* body = new QHBoxLayout;
  body->setSpacing(18);
  auto* left = new QVBoxLayout;
  left->setSpacing(12);
  calendarHint_ = makeHint(QStringLiteral("选择一个时段，查看剩余号源。"));
  auto* dates = new QHBoxLayout();
  dates->addWidget(calendarHint_, 1);
  weeks_ = new QComboBox(this);
  weeks_->setObjectName(QStringLiteral("bookingWeeks"));
  dates->addWidget(weeks_);
  left->addLayout(dates);
  grid_ = new SlotGrid(this);
  left->addWidget(grid_);
  legend_ = makeHint(QStringLiteral(
      "<span style='color:#2d644e'>● 可预约</span>　　 <span style='color:#80531b'>● 余号紧张</span>　　"
      "<span style='color:#9d3442'>● 已满</span>　　 灰色为不出诊或停诊"));
  left->addWidget(legend_);
  left->addSpacing(6);
  alternatives_ = new QLabel(this);
  left->addWidget(alternatives_);
  auto makeOptions = [this, left](QPushButton** buttons) {
    auto* line = new QHBoxLayout;
    line->setSpacing(10);
    for (int i = 0; i < 3; ++i) {
      auto* btn = buttons[i] = new QPushButton(this);
      btn->setCursor(Qt::PointingHandCursor);
      btn->setMinimumHeight(60);
      btn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
      line->addWidget(btn, 1);
      connect(btn, &QPushButton::clicked, this, [this, btn]() {
        selectChoice(btn->property("doctor").toInt(), btn->property("day").toInt(),
                     btn->property("slot").toInt());
      });
    }
    left->addLayout(line);
  };
  makeOptions(options_);
  referral_ = makeHint(QString());
  left->addWidget(referral_);
  makeOptions(referrals_);
  left->addStretch();
  body->addLayout(left, 3);

  auto* panel = new QFrame(this);
  panel->setObjectName(QStringLiteral("selectionPanel"));
  panel->setStyleSheet(QStringLiteral("#selectionPanel {background:#ffffff;border:1px solid #d6dfd7;border-radius:6px;}"));
  auto* side = new QVBoxLayout(panel);
  side->setContentsMargins(18, 16, 18, 16);
  side->setSpacing(12);
  side->addWidget(makeHint(QStringLiteral("预约详情")));
  slotInfo_ = new QLabel(this);
  slotInfo_->setObjectName(QStringLiteral("bookingSlotInfo"));
  slotInfo_->setWordWrap(true);
  slotInfo_->setMinimumWidth(215);
  slotInfo_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  side->addWidget(slotInfo_);
  side->addStretch();
  bookBtn_ = new QPushButton(QStringLiteral("确认预约"), this);
  bookBtn_->setObjectName(QStringLiteral("primary"));
  bookBtn_->setMinimumHeight(42);
  side->addWidget(bookBtn_);
  recoveryBtn_ = new QPushButton(panel);
  recoveryBtn_->setObjectName(QStringLiteral("primary"));
  recoveryBtn_->setMinimumHeight(42);
  side->addWidget(recoveryBtn_);
  connect(recoveryBtn_, &QPushButton::clicked, this, [this]() {
    if (recoveryPage_ == PAGE_MANAGE) {
      bool stillConflicts = false;
      {
        shared::Lock lock;
        const auto& h = db();
        const auto& st = state();
        if (conflictingBooking_ >= 0 && conflictingBooking_ < h.bookings.size()) {
          const auto& b = h.bookings[conflictingBooking_];
          stillConflicts = b.patient == st.patient && b.status == BOOKED && b.day == st.day && b.slot == st.slot;
        }
      }
      if (!stillConflicts) {
        updateSlotInfo();
        return;
      }
      state().jumpBooking = conflictingBooking_;
      onShowMyBookings();
      return;
    }
    if (recoveryPage_ != PAGE_BOOK) {
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(recoveryPage_);
      return;
    }
    const auto& h = db();
    const int selected = doctorCombo_->currentData().toInt();
    BookingOps::Choice first{};
    if (doctorCombo_->count() && selected >= 0 && selected < h.doctors.size() && !h.bookings.full() &&
        BookingOps::choices(h, state().patient, h.doctors[selected].dept, &first, 1)) {
      selectChoice(first.doctor, first.day, first.slot);
    } else {
      updateSlotInfo();
    }
  });
  myBookingsBtn_ = new QPushButton(QStringLiteral("查看我的预约"), this);
  myBookingsBtn_->setMinimumHeight(36);
  side->addWidget(myBookingsBtn_);
  body->addWidget(panel, 1);
  layout->addLayout(body, 1);

  connect(deptFilterCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &BookingPage::onDeptFilterChanged);
  connect(doctorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &BookingPage::onDoctorChanged);
  connect(grid_, &SlotGrid::slotClicked, this, &BookingPage::onSlotClicked);
  connect(weeks_, &QComboBox::activated, this, [this]() {
    state().day = weeks_->currentData().toInt();
    grid_->setFirstDay(state().day);
    grid_->setSelection(state().day, state().slot);
    updateSlotInfo();
  });
  connect(bookBtn_, &QPushButton::clicked, this, &BookingPage::onBook);
  connect(myBookingsBtn_, &QPushButton::clicked, this, &BookingPage::onShowMyBookings);
}

void BookingPage::refreshPage() {
  shared::Lock lock;
  Hospital& h = db();
  QtState& st = state();

  // 科室筛选（-1 = 全部）
  {
    const int keep = deptFilterCombo_->currentIndex();
    QSignalBlocker b(deptFilterCombo_);
    deptFilterCombo_->clear();
    deptFilterCombo_->addItem(QStringLiteral("全部科室"));
    for (int i = 0; i < h.depts.size(); ++i)
      deptFilterCombo_->addItem(QStringLiteral("%1  %2").arg(QString::fromUtf8(h.depts[i].code),
                                                             deptName(h, i)));
    if (keep >= 0 && keep < deptFilterCombo_->count())
      deptFilterCombo_->setCurrentIndex(keep);
    else
      deptFilterCombo_->setCurrentIndex(0);
  }

  QSignalBlocker filterBlock(deptFilterCombo_);
  if (st.jumpDept >= 0) {
    const int dept = st.jumpDept;
    st.jumpDept = -1;
    deptFilterCombo_->setCurrentIndex(dept + 1);
    BookingOps::Choice first{};
    if (BookingOps::choices(h, st.patient, dept, &first, 1)) {
      st.doctor = first.doctor;
      st.day = first.day;
      st.slot = first.slot;
    }
  }
  if (st.jumpToBooking) {
    st.jumpToBooking = false;
    st.doctor = st.jumpDoctor;
    st.day = st.jumpDay;
    st.slot = st.jumpSlot;
    if (st.doctor >= 0 && st.doctor < h.doctors.size())
      deptFilterCombo_->setCurrentIndex(h.doctors[st.doctor].dept + 1);
  }

  rebuildDoctorCombo();

  // 若当前医生不在筛选后的列表里，选第一个
  //
  // 注意：这里必须用 currentData()，不能用 currentIndex()。
  // 下拉框里的项目是「按科室筛选后的子集」，currentIndex 是它在列表中的位置，
  // 而网格要的是医生在 h.doctors 里的下标 —— 两者只有「全部科室」时才碰巧相等。
  // 用错会画出另一位医生的排班（表现为"上午显示有空闲、实际约不了"）。
  if (doctorCombo_->count() == 0) {
    grid_->setDoctor(-1);
  } else {
    grid_->setDoctor(doctorCombo_->currentData().toInt());
  }
  if (!ClinicCalendar::dated(st.day) || !ClinicCalendar::editable(st.day))
    st.day = ClinicCalendar::today();
  fillCalendarWeeks(weeks_, st.day);
  grid_->setFirstDay(weeks_->currentData().toInt());
  grid_->setSelection(st.day, st.slot);
  updateSlotInfo();
}

void BookingPage::rebuildDoctorCombo() {
  Hospital& h = db();
  QtState& st = state();
  const int filter = deptFilterCombo_->currentIndex() - 1;  // -1 = 全部

  const int keep = st.doctor;
  QSignalBlocker b(doctorCombo_);
  doctorCombo_->clear();
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (filter >= 0 && h.doctors[i].dept != filter) continue;
    doctorCombo_->addItem(QStringLiteral("%1  %2（%3 · %4）")
                              .arg(QString::fromUtf8(h.doctors[i].code),
                                   QString::fromUtf8(h.doctors[i].name), deptName(h, h.doctors[i].dept),
                                   QString::fromUtf8(h.doctors[i].title)),
                          i);  // 用 Qt::UserRole 存真实医生下标
  }
  // 恢复选中：按真实下标找
  int target = 0;
  for (int k = 0; k < doctorCombo_->count(); ++k)
    if (doctorCombo_->itemData(k).toInt() == keep) target = k;
  if (doctorCombo_->count() > 0) doctorCombo_->setCurrentIndex(target);
}

void BookingPage::selectChoice(int doctor, int day, int slot) {
  auto& st = state();
  st.jumpToBooking = true;
  st.jumpDoctor = doctor;
  st.jumpDay = day;
  st.jumpSlot = slot;
  refreshPage();
}

void BookingPage::onDeptFilterChanged(int) {
  rebuildDoctorCombo();
  // 换了科室筛选后医生列表变了，号源格子要跟着换人
  if (doctorCombo_->count() > 0)
    grid_->setDoctor(doctorCombo_->currentData().toInt());
  else
    grid_->setDoctor(-1);
  updateSlotInfo();
}

void BookingPage::onDoctorChanged(int) {
  if (doctorCombo_->count() > 0)
    grid_->setDoctor(doctorCombo_->currentData().toInt());
  else
    grid_->setDoctor(-1);
  updateSlotInfo();
}

void BookingPage::onSlotClicked(int day, int slot) {
  state().day = day;
  state().slot = slot;
  updateSlotInfo();
}

void BookingPage::onBook() {
  Hospital& h = db();
  QtState& st = state();

  const int patient = st.patient;
  if (patient < 0) {
    notifier().warn(QStringLiteral("请先选择患者"));
    return;
  }
  if (doctorCombo_->count() == 0) {
    notifier().warn(QStringLiteral("该科室下没有出诊医生"));
    return;
  }
  const int doctor = doctorCombo_->currentData().toInt();
  if (doctor < 0 || doctor >= h.doctors.size()) return;

  const auto receipt = BookingOps::create(h, patient, doctor, st.day, st.slot);
  if (receipt.result != BookingOps::OK) {
    const QString text = QString::fromUtf8(BookingOps::errorText(receipt.result));
    notifier().warn(text);
    updateSlotInfo();
    QMessageBox::information(this, QStringLiteral("预约未成功"), text);
    return;
  }
  const Booking& b = receipt.booking;
  const Doctor& doc = h.doctors[doctor];
  const int left = receipt.left;

  // ---- 凭证弹窗 ----
  QMessageBox box(this);
  box.setWindowTitle(QStringLiteral("预约成功"));
  box.setIcon(QMessageBox::Information);
  box.setTextFormat(Qt::RichText);
  box.setText(QStringLiteral("<b>预约凭证 %1</b>").arg(QString::fromUtf8(b.ticket)));
  box.setInformativeText(
      QStringLiteral("<table cellpadding='4'>"
                     "<tr><td>患者</td><td><b>%1</b></td></tr>"
                     "<tr><td>科室</td><td>%2</td></tr>"
                     "<tr><td>医生</td><td>%3 %4（%5）</td></tr>"
                     "<tr><td>时间</td><td>%6</td></tr>"
                     "<tr><td>地点</td><td>%7</td></tr>"
                     "<tr><td>该时段剩余号源</td><td><b>%8</b></td></tr>"
                     "</table>")
          .arg(patientLabel(h, patient), deptName(h, doc.dept), QString::fromUtf8(doc.code),
               QString::fromUtf8(doc.name), QString::fromUtf8(doc.title), timeText(st.day, st.slot),
               roomLabel(h, doc.room))
          .arg(left));
  QPushButton* goManage = box.addButton(QStringLiteral("查看我的预约"), QMessageBox::ActionRole);
  box.addButton(QStringLiteral("知道了"), QMessageBox::AcceptRole);
  box.exec();

  notifier().ok(QStringLiteral("预约成功：%1 预约 %2 %3，该时段剩余号源 %4")
                    .arg(patientName(h, patient), doctorName(h, doctor), timeText(st.day, st.slot))
                    .arg(left));

  if (box.clickedButton() == goManage) {
    st.jumpBooking = receipt.index;
    onShowMyBookings();
  }

  grid_->setDoctor(doctorCombo_->currentData().toInt());
  updateSlotInfo();
}

void BookingPage::onShowMyBookings() {
  QtState& st = state();
  if (!st.loggedIn) return;
  notifier().info(QStringLiteral("跳到预约管理，查看 %1 的预约").arg(patientName(db(), st.patient)));
  if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_MANAGE);
}

void BookingPage::updateSlotInfo() {
  Hospital& h = db();
  QtState& st = state();
  for (auto* btn : options_) btn->hide();
  for (auto* btn : referrals_) btn->hide();
  referral_->hide();
  alternatives_->clear();
  bookBtn_->setEnabled(false);
  bookBtn_->hide();
  recoveryBtn_->hide();
  conflictingBooking_ = -1;
  myBookingsBtn_->show();
  const bool hasDoctors = doctorCombo_->count() > 0;
  grid_->setVisible(hasDoctors);
  legend_->setVisible(hasDoctors);
  calendarHint_->setText(hasDoctors ? QStringLiteral("选择一个时段，查看剩余号源。")
                                    : QStringLiteral("当前科室没有医生排班可查看。"));
  auto recovery = [this](const QString& label, int page) {
    recoveryBtn_->setText(label);
    recoveryPage_ = page;
    recoveryBtn_->show();
  };
  if (!hasDoctors) {
    slotInfo_->setText(QStringLiteral("该科室暂无医生。可更换科室，或重新按症状找科室。"));
    recovery(QStringLiteral("按症状导诊"), PAGE_TRIAGE);
    return;
  }
  shared::Lock lock;
  const int doc = st.doctor = doctorCombo_->currentData().toInt();
  const Doctor& d = h.doctors[doc];
  const int day = st.day, slot = st.slot, dept = d.dept;
  const auto ss = slotState(h, doc, day, slot);
  const char* dup = BookingOps::sameSlotConflict(h, st.patient, day, slot);
  const bool available = !dup && h.remaining(doc, day, slot) > 0 && !h.bookings.full();
  bookBtn_->setEnabled(available);
  bookBtn_->setVisible(available);
  char rating[64];
  Rating::text(d, rating, sizeof(rating));
  QString reason = slotStateText(h, doc, day, slot);
  if (h.bookings.full()) reason = QStringLiteral("预约记录已达容量上限，请联系服务台。");
  else if (dup) reason = QStringLiteral("同一时段已有凭证 %1，请换一个时间或查看这张凭证。").arg(QString::fromUtf8(dup));
  const QString quota = h.hasSchedule(doc, day, slot) && ss != SLOT_STOPPED
      ? QStringLiteral("余 %1 / %2 号").arg(h.remaining(doc, day, slot)).arg(h.scheduleAt(doc, day, slot).quota)
      : QString();
  slotInfo_->setText(QStringLiteral(
      "<span style='font-size:20px;font-weight:600;'>%1</span>　%2<br>%3 · %4<p>患者评分　%5</p>"
      "<p style='color:#54665c'>出诊地点<br><span style='color:#23342d'>%6</span></p>"
      "<p style='font-size:16px'><b>%7</b>　%8</p><span style='color:%9'>%10</span>")
      .arg(doctorName(h, doc).toHtmlEscaped(), QString::fromUtf8(d.code).toHtmlEscaped(),
           deptName(h, dept).toHtmlEscaped(), QString::fromUtf8(d.title), QString::fromUtf8(rating),
           roomLabel(h, d.room).toHtmlEscaped(), timeText(day, slot), quota,
           available ? QStringLiteral("#2d644e") : QStringLiteral("#80531b"), reason));
  if (h.bookings.full()) return;
  if (dup) {
    for (int i = 0; i < h.bookings.size(); ++i)
      if (h.bookings[i].ticket == dup) { conflictingBooking_ = i; break; }
  }
  if (!available) {
    BookingOps::Choice first{};
    if (conflictingBooking_ >= 0) {
      recovery(QStringLiteral("查看冲突预约"), PAGE_MANAGE);
      myBookingsBtn_->hide();
    } else if (BookingOps::choices(h, st.patient, dept, &first, 1))
      recovery(QStringLiteral("选最早可约时段"), PAGE_BOOK);
    else recovery(QStringLiteral("查看其他科室"), PAGE_HOME);
  }

  auto setOption = [](QPushButton* button, int doctor, int day, int slot, const QString& title) {
    button->setProperty("doctor", doctor);
    button->setProperty("day", day);
    button->setProperty("slot", slot);
    button->setText(title);
    button->show();
  };
  // 同时段优先，其他时段按周内时间和综合分补齐；不自动下单。
  int ranked[kMaxDoctor];
  int n = dup ? 0 : DoctorRank::rank(h, dept, day, slot, ranked, kMaxDoctor);
  int count = 0;
  auto add = [&](int doctor, int dd, int ss2) {
    const QString title = QStringLiteral("%1  ·  %2\n余 %3 号    综合分 %4")
        .arg(timeText(dd, ss2), doctorName(h, doctor)).arg(h.remaining(doctor, dd, ss2))
        .arg(DoctorRank::score(h, doctor, dd, ss2));
    setOption(options_[count++], doctor, dd, ss2, title);
  };
  for (int i = 0; i < n && count < 3; ++i)
    if (ranked[i] != doc) add(ranked[i], day, slot);
  BookingOps::Choice other[kMaxDoctor + 3];
  const int more = BookingOps::choices(h, st.patient, dept, other, kMaxDoctor + 3);
  for (int i = 0; i < more && count < 3; ++i)
    if (other[i].day != day || other[i].slot != slot) add(other[i].doctor, other[i].day, other[i].slot);
  alternatives_->setText(count ? QStringLiteral("同科室可约号源    ·    选择后可在右侧确认")
                               : QStringLiteral("近四周暂无其他不冲突的同科室号源"));
  if (dup || !Referral::tightness(h, dept, day, slot)) return;

  int depts[3];
  const int total = Referral::recommend(h, dept, day, slot, depts, 3);
  referral_->setText(total ? QStringLiteral("该时段号源紧张    ·    以下科室有相同的关联症状，请核对科室后再预约")
                           : QStringLiteral("该时段暂无可推荐的相近科室，请尝试其他时段。"));
  referral_->show();
  for (int i = 0; i < total; ++i) {
    const int target = depts[i];
    int best;
    if (!DoctorRank::rank(h, target, day, slot, &best, 1)) continue;
    setOption(referrals_[i], best, day, slot,
        QStringLiteral("%1  ·  %2\n相似度 %3%    全科余 %4 号")
        .arg(deptName(h, target), doctorName(h, best)).arg(Referral::similarity(h, dept, target))
        .arg(Referral::freeSlots(h, target, day, slot)));
  }
}

}  // namespace qt
