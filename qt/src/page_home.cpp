// 患者首页按叫号、签到、待就诊的顺序展示当前最需要处理的凭证。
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
  root->setContentsMargins(24, 22, 24, 20);
  root->setSpacing(16);
  auto* top = new QHBoxLayout;
  greetLabel_ = makePageTitle(QString());
  greetLabel_->setTextFormat(Qt::PlainText);
  summaryLabel_ = makeHint(QString());
  summaryLabel_->setWordWrap(false);
  top->addWidget(greetLabel_);
  top->addStretch();
  top->addWidget(summaryLabel_);
  root->addLayout(top);
  cardLayout_ = new QVBoxLayout;
  root->addLayout(cardLayout_);

  auto* shortcuts = new QHBoxLayout;
  auto link = [&](const QString& text, int page) {
    auto* button = new QPushButton(text, body);
    button->setMinimumHeight(38);
    button->setCursor(Qt::PointingHandCursor);
    connect(button, &QPushButton::clicked, this, [this, page]() {
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(page);
    });
    shortcuts->addWidget(button, 1);
  };
  link(QStringLiteral("按症状导诊"), PAGE_TRIAGE);
  link(QStringLiteral("找医生"), PAGE_DOCTOR);
  link(QStringLiteral("我的预约与评价"), PAGE_MANAGE);
  link(QStringLiteral("院内导航"), PAGE_ROUTE);
  root->addLayout(shortcuts);
  auto* labels = new QHBoxLayout;
  labels->addWidget(makePageTitle(QStringLiteral("本周可约科室")));
  labels->addStretch();
  auto* hint = makeHint(QStringLiteral("已排除冲突时段，选科后可更换医生和时间"));
  hint->setWordWrap(false);
  labels->addWidget(hint);
  root->addLayout(labels);
  departments_ = new QGridLayout;
  departments_->setHorizontalSpacing(18);
  departments_->setVerticalSpacing(0);
  root->addLayout(departments_);
  root->addStretch();
}

void HomePage::refreshDepartments() {
  const Hospital& h = db();
  while (deptButtons_.size() < h.depts.size()) {
    const int i = static_cast<int>(deptButtons_.size());
    auto* btn = new QPushButton(this);
    btn->setMinimumHeight(54);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(QStringLiteral(
        "QPushButton{text-align:left;padding-left:12px;background:white;color:#243d31;"
        "border:none;border-bottom:1px solid #dfe7df;border-radius:0;}"
        "QPushButton:hover{background:#eaf1ea;color:#224c38;}"
        "QPushButton:focus{border:1px solid #54836b;}"
        "QPushButton:disabled{color:#606d65;background:#f0f2ee;}"));
    connect(btn, &QPushButton::clicked, this, [this, i]() {
      state().jumpDept = i;
      if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
    });
    departments_->addWidget(btn, i / 3, i % 3);
    deptButtons_.append(btn);
  }
  for (int i = 0; i < deptButtons_.size(); ++i) {
    auto* btn = deptButtons_[i];
    btn->setVisible(i < h.depts.size());
    if (i >= h.depts.size()) continue;
    BookingOps::Choice first{};
    const bool available = !h.bookings.full() && BookingOps::choices(h, state().patient, i, &first, 1);
    int remaining = 0;
    if (available) {
      for (int j = 0; j < h.doctors.size(); ++j)
        if (h.doctors[j].dept == i && h.remaining(j, first.day, first.slot) > 0)
          remaining += h.remaining(j, first.day, first.slot);
    }
    const QString text = available ? QStringLiteral("最早 %1  ·  余 %2").arg(timeText(first.day, first.slot)).arg(remaining)
                                   : QStringLiteral("本周暂无可约时段");
    btn->setText(deptName(h, i) + QLatin1Char('\n') + text);
    btn->setEnabled(available);
    btn->setToolTip(available ? QStringLiteral("查看 %1 等医生的排班").arg(doctorName(h, first.doctor)) : text);
  }
}

void HomePage::refreshPage() {
  shared::Lock lock;
  rebuildCards();
  refreshDepartments();
}

void HomePage::rebuildCards() {
  const auto& h = db();
  const int patient = state().patient;
  if (patient < 0 || patient >= h.patients.size()) return;
  greetLabel_->setText(QStringLiteral("你好，%1").arg(patientName(h, patient)));
  int active = 0, completed = 0, unrated = -1, best = -1, key = 1000;
  const Waiting* waiting = nullptr;
  for (int i = 0; i < h.bookings.size(); ++i) {
    const auto& b = h.bookings[i];
    if (b.patient != patient) continue;
    if (b.status == FINISHED) {
      ++completed;
      if (!b.rated) unrated = i;
    }
    if (b.status != BOOKED) continue;
    ++active;
    const Waiting* entry = nullptr;
    if (h.visits.checkedIn[i]) {
      for (int j = 0; j < h.waiting.size(); ++j) {
        const auto& w = h.waiting.at(j);
        if (w.patient == patient && w.doctor == b.doctor) { entry = &w; break; }
      }
    }
    const int priority = entry ? (entry->calledCount ? 0 : 1) : 2;
    const int value = priority * kMaxDay * kMaxSlot + b.day * kMaxSlot + b.slot;
    if (value < key) { best = i; key = value; waiting = entry; }
  }
  summaryLabel_->setText(QStringLiteral("待就诊  %1      /      已完成  %2").arg(active).arg(completed));
  while (auto* old = cardLayout_->takeAt(0)) {
    old->widget()->hide();
    old->widget()->deleteLater();
    delete old;
  }
  auto* hero = new QFrame(this);
  hero->setObjectName(QStringLiteral("nextVisit"));
  hero->setStyleSheet(QStringLiteral(
      "QFrame#nextVisit{background:#e6eee5;border:1px solid #d5e1d4;border-left:4px solid #48735b;border-radius:5px;}"));
  auto* layout = new QHBoxLayout(hero);
  layout->setContentsMargins(22, 18, 22, 18);
  auto* info = new QVBoxLayout;
  info->setSpacing(8);
  auto line = [&](const QString& text, const char* style) {
    auto* label = new QLabel(text, hero);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setStyleSheet(QString::fromLatin1(style));
    info->addWidget(label);
  };
  layout->addLayout(info, 1);
  cardLayout_->addWidget(hero);
  auto action = [&](const QString& text, int page, int index, bool primary) {
    auto* button = new QPushButton(text, hero);
    if (primary) button->setObjectName(QStringLiteral("primary"));
    button->setMinimumSize(116, 42);
    layout->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, page, index]() {
      auto* w = qobject_cast<MainWindow*>(window());
      if (!w) return;
      if (page == PAGE_ROUTE) { w->showVisitRoute(index); return; }
      if (index >= 0) state().jumpBooking = index;
      w->switchPage(page);
    });
  };
  const char* accent = "font-size:13px;font-weight:600;color:#375e4b;";
  const char* heading = "font-size:21px;font-weight:600;color:#203c30;";
  const char* sub = "font-size:14px;color:#4f6257;";
  if (best < 0) {
    line(QStringLiteral("就诊安排"), accent);
    line(unrated >= 0 ? QStringLiteral("就诊已完成，可以评价医生了") : QStringLiteral("当前没有待就诊预约"), heading);
    line(QStringLiteral("先选择科室和出诊时间。到院后，使用预约凭证签到候诊。"), sub);
    if (unrated >= 0) action(QStringLiteral("去评价"), PAGE_MANAGE, unrated, false);
    action(QStringLiteral("选择号源"), PAGE_BOOK, -1, true);
    return;
  }
  const auto& b = h.bookings[best];
  const auto& d = h.doctors[b.doctor];
  QString status = QStringLiteral("待签到");
  if (waiting) status = waiting->calledCount ? QStringLiteral("已叫到你，请前往诊室")
      : QStringLiteral("候诊中    前方还有 %1 人").arg(Queue::waitingAhead(h, patient, b.doctor));
  if (waiting) status += QStringLiteral("    /    排队号 %1").arg(waiting->queueNo);
  line(status + QStringLiteral("    /    凭证 ") + QString::fromUtf8(b.ticket), accent);
  line(timeText(b.day, b.slot) + QStringLiteral("    ") + deptName(h, d.dept) +
       QStringLiteral(" · ") + doctorName(h, b.doctor), heading);
  line(d.room >= 0 ? roomLabel(h, d.room) : QStringLiteral("诊室待安排"), sub);
  if (d.room >= 0) action(QStringLiteral("怎么去"), PAGE_ROUTE, best, false);
  action(waiting ? QStringLiteral("查看候诊") : QStringLiteral("签到候诊"), PAGE_QUEUE, best, true);
}
}  // namespace qt
