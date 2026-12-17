#include "page_home.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "service_extra.h"
#include "service_queue.h"

namespace qt {

HomePage::HomePage(QWidget* parent) : PageBase(parent) {
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto* scroll = new QScrollArea(this);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  outer->addWidget(scroll);
  auto* body = new QWidget;
  scroll->setWidget(body);
  auto* root = new QVBoxLayout(body);
  root->setContentsMargins(24, 20, 24, 18);
  root->setSpacing(14);

  auto* top = new QHBoxLayout;
  greetLabel_ = makePageTitle(QString());
  greetLabel_->setTextFormat(Qt::PlainText);
  top->addWidget(greetLabel_, 1);
  auto shortcut = [this, body, top](const QString& label, int page) {
    auto* button = new QPushButton(label, body);
    top->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, page]() {
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(page);
    });
  };
  shortcut(QStringLiteral("找医生"), PAGE_DOCTOR);
  shortcut(QStringLiteral("院内导航"), PAGE_ROUTE);
  root->addLayout(top);

  auto* panel = new QFrame(body);
  panel->setObjectName(QStringLiteral("nextVisit"));
  panel->setStyleSheet(QStringLiteral(
      "QFrame#nextVisit{background:#e6eee5;border:1px solid #d5e1d4;border-left:4px solid #48735b;border-radius:5px;}"));
  auto* visit = new QVBoxLayout(panel);
  visit->setContentsMargins(20, 17, 20, 17);
  visit->setSpacing(8);
  visitTitle_ = makePageTitle(QString());
  visitTitle_->setTextFormat(Qt::PlainText);
  visitTitle_->setWordWrap(true);
  visit->addWidget(visitTitle_);
  visitDetail_ = makeHint(QString());
  visitDetail_->setTextFormat(Qt::PlainText);
  visit->addWidget(visitDetail_);
  auto* buttons = new QHBoxLayout;
  mainAction_ = new QPushButton(panel);
  mainAction_->setObjectName(QStringLiteral("primary"));
  mainAction_->setMinimumHeight(38);
  secondaryAction_ = new QPushButton(panel);
  buttons->addWidget(mainAction_);
  buttons->addWidget(secondaryAction_);
  buttons->addStretch();
  visit->addLayout(buttons);
  root->addWidget(panel);

  connect(mainAction_, &QPushButton::clicked, this, &HomePage::openNextAction);
  connect(secondaryAction_, &QPushButton::clicked, this, [this]() {
    auto* w = qobject_cast<MainWindow*>(window());
    if (!w) return;
    if (secondaryPage_ == PAGE_ROUTE) w->showVisitRoute(activeBooking_);
    else w->switchPage(secondaryPage_);
  });

  auto* labels = new QHBoxLayout;
  auto* listTitle = makePageTitle(QStringLiteral("按科室预约"));
  listTitle->setStyleSheet(QStringLiteral("font-size:18px;font-weight:600;color:#20382d;"));
  labels->addWidget(listTitle, 1);
  auto* slotHint = makeHint(QStringLiteral("已跳过冲突时段"));
  slotHint->setWordWrap(false);
  labels->addWidget(slotHint);
  root->addLayout(labels);
  deptEmpty_ = makeHint(QStringLiteral("本周没有可约时段。可查看医生排班，或核对已有预约。"));
  deptEmpty_->setObjectName(QStringLiteral("homeNoSlots"));
  root->addWidget(deptEmpty_);
  departments_ = new QGridLayout;
  departments_->setHorizontalSpacing(16);
  departments_->setVerticalSpacing(0);
  root->addLayout(departments_);
  root->addStretch();
}

void HomePage::refreshDepartments() {
  const Hospital& h = db();
  while (deptButtons_.size() < h.depts.size()) {
    const int i = static_cast<int>(deptButtons_.size());
    auto* btn = new QPushButton(this);
    btn->setMinimumHeight(50);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(QStringLiteral(
        "QPushButton{text-align:left;padding-left:12px;background:white;color:#243d31;"
        "border:none;border-bottom:1px solid #dfe7df;border-radius:0;}"
        "QPushButton:hover{background:#eaf1ea;color:#224c38;}"
        "QPushButton:focus{border:1px solid #54836b;}"));
    connect(btn, &QPushButton::clicked, this, [this, i]() {
      state().jumpDept = i;
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
    });
    departments_->addWidget(btn, i / 3, i % 3);
    deptButtons_.append(btn);
  }

  bool any = false;
  for (int i = 0; i < deptButtons_.size(); ++i) {
    auto* btn = deptButtons_[i];
    btn->setVisible(i < h.depts.size());
    if (i >= h.depts.size()) continue;
    BookingOps::Choice first{};
    const bool available = !h.bookings.full() && BookingOps::choices(h, state().patient, i, &first, 1);
    any |= available;
    int remaining = 0;
    if (available)
      for (int j = 0; j < h.doctors.size(); ++j)
        if (h.doctors[j].dept == i) remaining += h.remaining(j, first.day, first.slot);
    const auto next = available ? QStringLiteral("%1  ·  余 %2 号").arg(timeText(first.day, first.slot)).arg(remaining)
                                : QStringLiteral("本周暂无可约 · 查看排班");
    btn->setText(deptName(h, i) + QLatin1Char('\n') + next);
  }
  deptEmpty_->setText(h.bookings.full() ? QStringLiteral("预约记录已达容量上限，请联系服务台。")
                                        : QStringLiteral("本周没有可约时段。可查看排班或核对已有预约。"));
  deptEmpty_->setVisible(!any);
}

void HomePage::refreshPage() {
  shared::Lock lock;
  refreshVisit();
  refreshDepartments();
}

void HomePage::refreshVisit() {
  const auto& h = db();
  const int patient = state().patient;
  if (patient < 0 || patient >= h.patients.size()) return;
  greetLabel_->setText(QStringLiteral("你好，%1").arg(patientName(h, patient)));

  int unread = 0;
  for (int i = h.visits.notices.size() - 1; i >= 0; --i) {
    const auto& notice = h.visits.notices.at(i);
    if (notice.seq <= h.visits.readThrough[patient]) break;
    if (h.bookings[notice.oldIndex].patient == patient) ++unread;
  }
  const auto visit = nextVisit(h, patient);
  activeBooking_ = visit.booking;
  const Waiting* waiting = visit.waiting;
  int pendingStop = -1;
  for (int i = h.bookings.size() - 1; i >= 0; --i) {
    const auto& b = h.bookings[i];
    if (b.patient == patient && b.status == STOPPED_PENDING) { pendingStop = i; break; }
  }
  int pendingRating = -1;
  if (activeBooking_ < 0) {
    for (int i = h.bookings.size() - 1; i >= 0; --i) {
      const auto& b = h.bookings[i];
      if (b.patient == patient && b.status == FINISHED && !b.rated) { pendingRating = i; break; }
    }
  }

  nextBooking_ = activeBooking_;
  readNotices_ = unread > 0 && !(waiting && waiting->calledCount);
  const auto action = [this](const QString& title, const QString& text, const QString& primary,
                             int page, const QString& secondary, int otherPage) {
    visitTitle_->setText(title);
    visitDetail_->setText(text);
    mainAction_->setText(primary);
    nextPage_ = page;
    secondaryAction_->setText(secondary);
    secondaryPage_ = otherPage;
  };
  if (readNotices_) {
    action(QStringLiteral("有 %1 条预约变更待查看").arg(unread),
           pendingStop >= 0 ? QStringLiteral("有停诊预约等待你选择新的就诊安排。") :
               QStringLiteral("先核对凭证、时间和诊室，再按更新后的安排就诊。"),
           QStringLiteral("查看预约变更"), PAGE_HOME, QStringLiteral("预约记录"), PAGE_MANAGE);
    return;
  }
  if (pendingStop >= 0 && !(waiting && waiting->calledCount)) {
    nextBooking_ = pendingStop;
    action(QStringLiteral("有停诊预约待改约"), QStringLiteral("打开原凭证，选择新医生或新时间。"),
           QStringLiteral("处理停诊"), PAGE_MANAGE, QStringLiteral("查看号源"), PAGE_BOOK);
    return;
  }
  if (activeBooking_ >= 0) {
    const auto& booking = h.bookings[activeBooking_];
    const auto& doctor = h.doctors[booking.doctor];
    const auto appointment = QStringLiteral("%1 · %2 · %3").arg(timeText(booking.day, booking.slot),
        doctorLabel(h, booking.doctor), roomLabel(h, doctor.room));
    if (waiting && waiting->calledCount) {
      action(QStringLiteral("已叫到你 · %1 号").arg(waiting->queueNo), appointment,
             QStringLiteral("查看候诊"), PAGE_QUEUE, QStringLiteral("怎么去"), PAGE_ROUTE);
    } else if (waiting) {
      action(QStringLiteral("候诊中 · 前方 %1 人").arg(Queue::waitingAhead(h, patient, booking.doctor, booking.day, booking.slot)),
             appointment + QStringLiteral(" · %1 号").arg(waiting->queueNo),
             QStringLiteral("查看候诊"), PAGE_QUEUE, QStringLiteral("怎么去"), PAGE_ROUTE);
    } else if (ClinicCalendar::dated(booking.day) && booking.day < ClinicCalendar::today()) {
      action(QStringLiteral("已过预约日期"), appointment,
             QStringLiteral("查看或改约"), PAGE_MANAGE, QStringLiteral("查看号源"), PAGE_BOOK);
    } else if (!ClinicCalendar::currentVisit(booking.day, booking.slot)) {
      action(QStringLiteral("下一次就诊"), appointment,
             QStringLiteral("查看预约"), PAGE_MANAGE, QStringLiteral("怎么去"), PAGE_ROUTE);
    } else {
      action(QStringLiteral("今日就诊 · 待签到"), appointment,
             QStringLiteral("签到候诊"), PAGE_QUEUE, QStringLiteral("怎么去"), PAGE_ROUTE);
    }
    if (doctor.room < 0) {
      secondaryAction_->setText(QStringLiteral("预约记录"));
      secondaryPage_ = PAGE_MANAGE;
    }
    return;
  }
  if (pendingRating >= 0) {
    nextBooking_ = pendingRating;
    action(QStringLiteral("就诊已完成"), QStringLiteral("可以给上一次就诊的医生打分。"),
           QStringLiteral("去评价"), PAGE_MANAGE, QStringLiteral("查看号源"), PAGE_BOOK);
    return;
  }
  action(QStringLiteral("当前没有待就诊预约"),
         QStringLiteral("不确定挂哪科，可以从症状开始。已知道科室时可直接查看号源。"),
         QStringLiteral("按症状导诊"), PAGE_TRIAGE, QStringLiteral("查看号源"), PAGE_BOOK);
}

void HomePage::openNextAction() {
  auto* w = qobject_cast<MainWindow*>(window());
  if (!w) return;
  if (readNotices_) { w->showNotices(); return; }
  if (nextBooking_ >= 0) state().jumpBooking = nextBooking_;
  w->switchPage(nextPage_);
}
}  // namespace qt
