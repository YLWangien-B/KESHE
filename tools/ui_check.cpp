// 测试入口与产品分离。使用 Qt 控件和真实信号槽，在独立的六文件样本上完成患者、管理和医生流程。
#include <QApplication>
#include <QCheckBox>
#include <QDateEdit>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>

#include "floor_plan.h"
#include "login_dialog.h"
#include "symptom_text.h"
#include "qt_app.h"
#include "qt_common.h"
#include "qt_role.h"
#include "qt_theme.h"
#include "service_extra.h"
#include "service_queue.h"
#include "shared_db.h"

using namespace qt;
static int checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
  std::printf("[FAIL] UI line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

// 保留正常布局、字体、显示与模态事件，不占用桌面焦点。
class InvisibleWindows final : public QObject {
  bool eventFilter(QObject* o, QEvent* e) override {
    if (e->type() == QEvent::Polish) {
      if (auto* w = qobject_cast<QWidget*>(o); w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
    }
    return false;
  }
};

static bool click(QWidget& w, const QString& text) {
  QApplication::processEvents();
  for (auto* b : w.findChildren<QPushButton*>()) {
    if (b->isVisible() && b->isEnabled() && b->text().startsWith(text)) {
      b->click();
      QApplication::processEvents();
      return true;
    }
  }
  std::printf("[missing] %s\n", text.toUtf8().constData());
  return false;
}

static bool shot(QWidget& w, const QString& name) {
  QApplication::processEvents();
  return w.grab().save("build/manual_shots/" + name + ".png");
}

// 让主窗口的 700ms 轮询按生产配置运行。
static void poll() {
  QEventLoop loop;
  QTimer::singleShot(850, &loop, &QEventLoop::quit);
  loop.exec();
}

static int patientFlow(MainWindow& w) {
  auto& h = db();
  CHECK(w.currentPage() == PAGE_HOME);
  w.switchPage(PAGE_REGISTRY);
  CHECK(w.currentPage() == PAGE_HOME);
  w.switchPage(PAGE_QUEUE);
  auto* queueEmpty = w.findChild<QWidget*>("queueEmpty");
  CHECK(queueEmpty && queueEmpty->isVisible() && shot(w, "queue-empty"));
  CHECK(click(w, "去预约") && w.currentPage() == PAGE_BOOK);
  w.switchPage(PAGE_MANAGE);
  auto* manageEmpty = w.findChild<QWidget*>("manageEmpty");
  CHECK(manageEmpty && manageEmpty->isVisible() && shot(w, "manage-empty"));
  CHECK(click(w, "去预约") && w.currentPage() == PAGE_BOOK);
  state().jumpToBooking = true;
  state().jumpDoctor = h.findDoctor("D1");
  const int today = ClinicCalendar::today();
  auto* weeks = w.findChild<QComboBox*>("bookingWeeks");
  CHECK(weeks && weeks->count() == 4);
  weeks->setCurrentIndex(1);
  weeks->activated(1);
  CHECK(state().day == today + 7);
  state().jumpDay = today + 1;
  state().jumpSlot = 0;
  w.switchPage(PAGE_BOOK);
  CHECK(click(w, "选最早可约时段") && state().day == today && state().slot == 0);
  {
    const int dept = h.depts.push(Department{});
    CHECK(dept >= 0);
    std::snprintf(h.depts[dept].name, sizeof(Department::name), "%s", "暂无医生样例");
    state().jumpDept = dept;
    w.switchPage(PAGE_BOOK);
    auto* info = w.findChild<QLabel*>("bookingSlotInfo");
    CHECK(info && info->text().contains("暂无医生") && shot(w, "booking-empty"));
    CHECK(click(w, "按症状导诊") && w.currentPage() == PAGE_TRIAGE);
    CHECK(h.depts.removeAt(dept));
  }
  w.switchPage(PAGE_HOME);
  CHECK(click(w, "找医生") && w.currentPage() == PAGE_DOCTOR);
  auto* search = w.findChild<QLineEdit*>("doctorSearch");
  CHECK(search && search->isVisible());
  search->setText("RA101");
  QTableWidget* doctors = nullptr;
  for (auto* t : w.findChildren<QTableWidget*>())
    if (t->isVisible() && t->columnCount() == 8) doctors = t;
  CHECK(doctors && doctors->rowCount() == 1 && doctors->item(0, 0)->text() == "D1");
  doctors->selectRow(0);
  CHECK(click(w, "从一楼电梯口导航") && w.currentPage() == PAGE_ROUTE && state().routeTo == h.findRoom("RA101"));
  w.switchPage(PAGE_DOCTOR);
  CHECK(click(w, "查看所选医生的排班") && state().doctor == 0 && w.currentPage() == PAGE_BOOK);
  w.switchPage(PAGE_DOCTOR);
  CHECK(click(w, "重置") && doctors->rowCount() == h.doctors.size());
  w.switchPage(PAGE_HOME);
  CHECK(click(w, "按症状导诊"));
  auto* keywords = w.findChild<QPlainTextEdit*>("symptomKeywords");
  CHECK(keywords && keywords->isVisible());
  const auto symptom = [&h](const char* name) { return h.symptomGraph.findSymptom(name); };
  const auto token = [&](const char* name) {
    return w.findChild<QPushButton*>(QStringLiteral("symptomReview_%1").arg(symptom(name)));
  };
  const auto hasToken = [&](const char* name, const QString& action) {
    auto* b = token(name);
    return b && b->isVisible() && b->accessibleName().startsWith(action);
  };
  auto* results = w.findChild<QTableWidget*>("triageResults");
  auto* audience = w.findChild<QComboBox*>("triageAudience");
  CHECK(results && audience);

  keywords->setPlainText("不发烧，可能有点咳嗽，嗓子也疼");
  CHECK(click(w, "提取症状") && results->rowCount() == 0);
  CHECK(hasToken("咽痛", "移除") && hasToken("发热", "纳入") && hasToken("咳嗽", "纳入"));
  CHECK(click(w, "开始导诊") && results->rowCount() == 1 && results->item(0, 1)->text() == "咽痛 +2");
  token("咳嗽")->click();
  CHECK(results->rowCount() == 0 && click(w, "开始导诊") && results->rowCount() > 1);

  // 人工排除后重复提取，不能在后台重新勾上。只清描述时保留人工纳入项。
  keywords->setPlainText("头疼 发烧");
  CHECK(click(w, "提取症状") && hasToken("头痛", "移除") && hasToken("发热", "移除"));
  token("头痛")->click();
  CHECK(click(w, "提取症状") && hasToken("头痛", "纳入") && hasToken("咳嗽", "移除"));
  keywords->clear();
  CHECK(!hasToken("发热", "移除") && !hasToken("头痛", "纳入") && hasToken("咳嗽", "移除"));
  keywords->setPlainText("头");
  keywords->clear();  // 清空未经提取的草稿也开启新描述
  keywords->setPlainText("头疼");
  CHECK(click(w, "提取症状") && hasToken("头痛", "移除") && hasToken("咳嗽", "移除"));
  const auto repeat = matchSymptomText(h.symptomGraph, "无发烧和咳嗽，但喉咙疼，发热");
  CHECK(repeat.present.size() == 1 && repeat.uncertain.contains(symptom("发热")) &&
        repeat.excluded.contains(symptom("咳嗽")));
  const auto absent = matchSymptomText(h.symptomGraph, "发烧也没有，未出现明显胸闷");
  CHECK(absent.present.isEmpty() && absent.excluded.size() == 2);
  CHECK(click(w, "清空"));
  keywords->setPlainText("发热 咳嗽 咳痰 胸闷 心悸 气短 头晕 头痛 腹痛");
  CHECK(click(w, "提取症状") && hasToken("腹痛", "纳入") && !token("腹痛")->isEnabled());
  token("咳痰")->click();
  CHECK(token("腹痛")->isEnabled());
  token("腹痛")->click();
  CHECK(hasToken("腹痛", "移除"));

  CHECK(click(w, "清空"));
  keywords->setPlainText("老咳，可能头疼，没发烧");
  CHECK(click(w, "开始导诊") && results->rowCount() == 0);
  CHECK(click(w, "开始导诊") && results->rowCount() == 2 && results->item(0, 0)->text() == "呼吸内科");
  CHECK(shot(w, "triage-result"));
  audience->setCurrentText("儿童");
  CHECK(results->item(0, 0)->text() == "儿科" && results->item(0, 2)->text() == "2");
  CHECK(shot(w, "triage-child"));
  audience->setCurrentText("成人");
  CHECK(results->rowCount() == 1 && results->item(0, 0)->text() == "呼吸内科" && results->item(0, 2)->text() == "3");
  CHECK(click(w, "开始导诊") && results->rowCount() == 1 && results->item(0, 1)->text() == "咳嗽 +3");
  keywords->setPlainText("头疼");
  CHECK(click(w, "提取症状") && click(w, "开始导诊"));
  audience->setCurrentText("儿童");
  CHECK(results->rowCount() == 1 && results->item(0, 0)->text() == "神经内科");
  audience->setCurrentText("未选择");
  CHECK(click(w, "去预约该科室") && w.currentPage() == PAGE_BOOK);
  w.switchPage(PAGE_HOME);
  CHECK(click(w, "心血管内科"));
  CHECK(w.currentPage() == PAGE_BOOK && state().day == today && state().slot == 0);
  CHECK(shot(w, "booking-preview"));
  bool viewed = false;
  QTimer::singleShot(50, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* box = qobject_cast<QMessageBox*>(top);
      if (!box || !box->isVisible()) continue;
      viewed = box->text().contains("TK0001") && click(*box, "查看我的预约");
      if (!viewed) box->reject();
      return;
    }
  });
  CHECK(click(w, "确认预约"));
  CHECK(viewed && h.bookings.size() == 1 && w.currentPage() == PAGE_MANAGE);
  CHECK(!manageEmpty->isVisible());
  state().jumpToBooking = true;
  state().jumpDoctor = h.bookings[0].doctor;
  state().jumpDay = h.bookings[0].day;
  state().jumpSlot = h.bookings[0].slot;
  w.switchPage(PAGE_BOOK);
  CHECK(shot(w, "booking-conflict"));
  CHECK(click(w, "查看冲突预约") && w.currentPage() == PAGE_MANAGE);
  const int doc = h.bookings[0].doctor;
  CHECK(shot(w, "my-ticket"));
  CHECK(click(w, "就诊路线") && w.currentPage() == PAGE_ROUTE && state().routeValid);
  CHECK(state().routeTo == h.doctors[doc].room && state().route.found);
  CHECK(shot(w, "visit-route"));
  state().routeFrom = h.findRoom("RA107");
  state().routeTo = h.findRoom("RA207");
  state().jumpToRoom = true;
  w.switchPage(PAGE_ROUTE);
  CHECK(state().route.totalDistance == 20);
  auto* lifts = w.findChild<QCheckBox*>("liftOnly");
  CHECK(lifts && lifts->isVisible());
  lifts->click();
  CHECK(state().route.totalDistance == 80 && state().route.floorChanges == 1);
  auto* plan = w.findChild<FloorPlanView*>("floorPlan");
  auto* steps = w.findChild<QListWidget*>("routeSteps");
  auto* playback = w.findChild<QLabel*>("routePlaybackStatus");
  CHECK(plan && steps && playback && plan->hasPlayback() && steps->count() == 4);
  CHECK(click(w, "播放路线") && plan->isPlaying());
  poll();
  CHECK(click(w, "暂停") && !plan->isPlaying() && plan->currentStep() >= 1);
  steps->setCurrentRow(1);
  CHECK(plan->currentStep() == 1 && playback->text().contains("乘电梯"));
  CHECK(shot(w, "elevator"));
  CHECK(click(w, "继续播放") && plan->isPlaying());
  steps->setCurrentRow(3);
  CHECK(!plan->isPlaying() && playback->text().contains("已到达"));
  CHECK(click(w, "重播路线") && plan->currentStep() == 0);
  w.switchPage(PAGE_HOME);
  CHECK(!plan->isPlaying());
  w.switchPage(PAGE_ROUTE);
  CHECK(click(w, "交换起终点") && state().routeFrom == h.findRoom("RA207") && state().route.totalDistance == 80);
  CHECK(plan->currentStep() == 0 && !plan->isPlaying());
  lifts->click();
  CHECK(state().route.totalDistance == 20);
  w.switchPage(PAGE_HOME);
  CHECK(click(w, "签到候诊") && w.currentPage() == PAGE_QUEUE);
  CHECK(!queueEmpty->isVisible() && click(w, "签到排队") && h.visits.checkedIn[0]);
  CHECK(shot(w, "checked-in"));
  w.switchPage(PAGE_HOME);
  int patient = -1;
  CHECK(Queue::callNext(h, doc, patient, today, 0) == QUEUE_OK && patient == state().patient);
  poll();
  CHECK(shot(w, "called"));
  CHECK(click(w, "已叫到你") && w.currentPage() == PAGE_QUEUE);
  const int other = doc == h.findDoctor("D1") ? h.findDoctor("D3") : h.findDoctor("D1");
  // 管理端在患者确认取消时换班，旧确认不能取消接班医生的凭证。
  state().jumpBooking = 0;
  w.switchPage(PAGE_MANAGE);
  bool shifted = false;
  QTimer::singleShot(60, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* box = qobject_cast<QMessageBox*>(top);
      if (!box || !box->isVisible() || box->windowTitle() != "确认取消预约") continue;
      shifted = Shift::transfer(h, doc, today, 0, other).moved == 1;
      box->button(QMessageBox::Yes)->click();
      return;
    }
  });
  CHECK(click(w, "取消预约") && shifted);
  CHECK(h.bookings[0].doctor == other && h.bookings[0].status == BOOKED && !h.visits.checkedIn[0]);
  CHECK(StopClinic::resume(h, doc, today, 0));
  CHECK(StopClinic::apply(h, other, today, 0) == 1 && h.bookings[0].status == STOPPED_PENDING);
  poll();
  auto* called = w.findChild<QPushButton*>("calledButton");
  CHECK(called && !called->isVisible());
  auto* notify = w.findChild<QPushButton*>("noticeButton");
  CHECK(notify && notify->text().contains("(2)"));
  w.switchPage(PAGE_HOME);
  CHECK(shot(w, "home-notice"));
  bool notices = false;
  QTimer::singleShot(60, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* dialog = qobject_cast<QDialog*>(top);
      if (!dialog || !dialog->isVisible()) continue;
      auto* list = dialog->findChild<QListWidget*>();
      notices = list && list->count() == 2 && list->item(0)->text().contains("停诊待改约") &&
                list->item(1)->text().contains("医生换班") && shot(*dialog, "notice");
      if (notices) {
        list->setCurrentRow(1);
        notices = shot(*dialog, "shift");
      }
      if (!click(*dialog, "全部标为已读")) dialog->reject();
      return;
    }
  });
  CHECK(click(w, "查看预约变更"));
  CHECK(notices && h.visits.readThrough[state().patient] == 2 && notify->text() == "预约提醒");
  CHECK(click(w, "处理停诊") && w.currentPage() == PAGE_MANAGE);
  bool defaultChoice = false;
  QTimer::singleShot(60, &w, [&]() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog || dialog->objectName() != "stopRebooking") return;
    auto* sameTime = dialog->findChild<QRadioButton*>("stopSameTime");
    auto* sameDoctor = dialog->findChild<QRadioButton*>("stopSameDoctor");
    auto* choices = dialog->findChild<QComboBox*>("stopChoices");
    defaultChoice = sameTime && sameTime->isChecked() && sameDoctor && sameDoctor->isEnabled() &&
        choices && choices->currentText().contains(doctorName(h, doc));
    if (!defaultChoice || !click(*dialog, "稍后处理")) dialog->reject();
  });
  CHECK(click(w, "处理停诊") && defaultChoice && h.bookings[0].status == STOPPED_PENDING);

  bool choseOtherTime = false;
  QTimer::singleShot(60, &w, [&]() {
    auto* listDialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!listDialog || listDialog->windowTitle() != "预约提醒") return;
    QTimer::singleShot(60, &w, [&]() {
      auto* choicesDialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!choicesDialog || choicesDialog->objectName() != "stopRebooking") return;
      auto* sameDoctor = choicesDialog->findChild<QRadioButton*>("stopSameDoctor");
      auto* choices = choicesDialog->findChild<QComboBox*>("stopChoices");
      if (sameDoctor) sameDoctor->click();
      choseOtherTime = sameDoctor && sameDoctor->isChecked() && choices &&
          choices->currentText().contains(doctorName(h, other));
      if (!choseOtherTime || !click(*choicesDialog, "确认改约")) choicesDialog->reject();
    });
    if (!click(*listDialog, "选择改约方案")) listDialog->reject();
  });
  QTimer::singleShot(350, &w, []() {
    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->accept();
  });
  CHECK(click(w, "预约提醒") && choseOtherTime && h.bookings[0].status == RESCHEDULED);
  const auto& replacement = h.bookings[h.bookings.size() - 1];
  CHECK(replacement.doctor == other && (replacement.day != today || replacement.slot != 0));
  w.switchPage(PAGE_QUEUE);
  CHECK(!queueEmpty->isVisible());
  CHECK(Queue::checkIn(h, state().patient, h.bookings[1].doctor, 1) == QUEUE_WRONG_DAY);
  CHECK(BookingOps::cancel(h, state().patient, h.bookings[1].ticket).result == BookingOps::OK);
  poll();
  CHECK(queueEmpty->isVisible() && click(w, "去预约") && w.currentPage() == PAGE_BOOK);
  const int dept = h.doctors[doc].dept;
  {
    shared::Lock lock;
    for (int i = 0; i < h.doctors.size(); ++i) {
      if (h.doctors[i].dept != dept) continue;
      for (int day = today; day < today + ClinicCalendar::kDays; ++day)
        for (int slot = 0; slot < ClinicCalendar::kSlots; ++slot)
          if (h.hasSchedule(i, day, slot)) {
            auto shift = h.scheduleAt(i, day, slot);
            shift.stopped = true;
            h.updateSchedule(i, day, slot, shift);
          }
    }
    shared::bump();
  }
  state().jumpDept = dept;
  w.switchPage(PAGE_BOOK);
  CHECK(click(w, "查看其他科室") && w.currentPage() == PAGE_HOME);
  CHECK(click(w, "心血管内科") && w.currentPage() == PAGE_BOOK);
  CHECK(Health::check(h).ok());
  return 0;
}

static int liveUpdatesFlow(MainWindow& w) {
  auto& h = db();
  const int patient = state().patient;
  const int doctorLate = h.findDoctor("D4"), doctorEarly = h.findDoctor("D5"), doctorChanged = h.findDoctor("D7");
  const int today = ClinicCalendar::today();
  const auto later = BookingOps::create(h, patient, doctorLate, today, 1);
  const auto earlier = BookingOps::create(h, patient, doctorEarly, today, 0);
  CHECK(later.result == BookingOps::OK && earlier.result == BookingOps::OK);
  CHECK(BookingOps::create(h, patient, doctorChanged, today + 2, 0).result == BookingOps::OK);
  CHECK(StopClinic::apply(h, doctorChanged, today + 2, 0) == 1);
  CHECK(Queue::checkIn(h, patient, doctorLate, later.index) == QUEUE_OK &&
        Queue::checkIn(h, patient, doctorEarly, earlier.index) == QUEUE_OK);
  w.switchPage(PAGE_HOME);

  bool callsEntered = false, dialogOpenedQueue = false;
  QTimer::singleShot(80, &w, [&]() {
    int who = -1;
    callsEntered = Queue::callNext(h, doctorLate, who, today, 1) == QUEUE_OK &&
                   Queue::callNext(h, doctorEarly, who, today, 0) == QUEUE_OK;
  });
  QTimer::singleShot(1000, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* dialog = qobject_cast<QDialog*>(top);
      if (!dialog || !dialog->isVisible() || dialog->windowTitle() != "预约提醒") continue;
      auto* called = dialog->findChild<QPushButton*>("noticeDialogCall");
      if (called && called->isVisible() && called->text().contains(doctorName(h, doctorEarly))) {
        dialogOpenedQueue = shot(*dialog, "called-during-notice");
        called->click();
      } else {
        dialog->reject();
      }
      return;
    }
  });
  CHECK(click(w, "查看预约变更") && callsEntered && dialogOpenedQueue && w.currentPage() == PAGE_QUEUE);
  auto* tickets = w.findChild<QTableWidget*>("patientQueueTickets");
  CHECK(tickets && tickets->currentRow() >= 0 &&
        tickets->item(tickets->currentRow(), 0)->text() == QString::fromUtf8(earlier.booking.ticket));

  w.switchPage(PAGE_HOME);
  auto* toolbar = w.findChild<QPushButton*>("calledButton");
  CHECK(toolbar && toolbar->text().contains(doctorName(h, doctorEarly)) && toolbar->isVisible());
  CHECK(click(w, "查看候诊") && tickets->item(tickets->currentRow(), 0)->text() == QString::fromUtf8(earlier.booking.ticket));
  CHECK(Queue::finish(h, patient, doctorEarly, today, 0) == QUEUE_OK);
  poll();
  CHECK(tickets->currentRow() >= 0 &&
        tickets->item(tickets->currentRow(), 0)->text() == QString::fromUtf8(later.booking.ticket));

  const Booking active = later.booking;
  state().jumpToBooking = true;
  state().jumpDoctor = active.doctor;
  state().jumpDay = active.day;
  state().jumpSlot = active.slot;
  w.switchPage(PAGE_BOOK);
  CHECK(BookingOps::cancel(h, patient, active.ticket).result == BookingOps::OK);
  // 赶在下一次轮询前点旧冲突入口，应留在原页刷新号源。
  for (auto* button : w.findChildren<QPushButton*>())
    if (button->isVisible() && button->text() == "查看冲突预约") {
      button->click();
      break;
    }
  CHECK(w.currentPage() == PAGE_BOOK);
  bool bookable = false;
  for (auto* button : w.findChildren<QPushButton*>())
    if (button->isVisible() && button->isEnabled() && button->text() == "确认预约") bookable = true;
  CHECK(bookable && Health::check(h).ok());
  return 0;
}

static int adminFlow(MainWindow& w) {
  auto& h = db();
  const int today = ClinicCalendar::today();
  CHECK(w.currentPage() == PAGE_QUEUE);
  CHECK(!w.findChild<QPushButton*>("demoClockControl") && !shared::setDemoTime(today, 0));
  w.switchPage(PAGE_BOOK);
  CHECK(w.currentPage() == PAGE_QUEUE);
  CHECK(BookingOps::create(h, 0, 0, today, 0).result == BookingOps::OK);
  CHECK(Queue::checkIn(h, 0, 0, 0) == QUEUE_OK);
  w.switchPage(PAGE_QUEUE);
  CHECK(click(w, "叫下一位"));
  CHECK(shot(w, "queue-admin"));
  CHECK(click(w, "就诊完成") && h.bookings[0].status == FINISHED);
  CHECK(BookingOps::create(h, 1, 0, today, 0).result == BookingOps::OK);
  w.switchPage(PAGE_SCHEDULE);
  QTableWidget* grid = nullptr;
  for (auto* t : w.findChildren<QTableWidget*>())
    if (t->isVisible() && t->columnCount() == 7 && t->rowCount() == 2) grid = t;
  CHECK(grid);
  grid->setCurrentCell(0, 0);
  grid->cellClicked(0, 0);
  CHECK(shot(w, "impact"));
  bool previewVerified = false;
  const auto auditBefore = shared::opFillCount();
  QTimer::singleShot(60, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* box = qobject_cast<QDialog*>(top);
      if (!box || !box->isVisible() || box->objectName() != "stopPreview") continue;
      auto* list = box->findChild<QListWidget*>();
      previewVerified = list && list->count() == 1 && list->item(0)->text().contains("TK0002") &&
                        h.bookings.size() == 2 &&
                        shared::opFillCount() == auditBefore && !h.visits.serial && !h.scheduleAt(0, today, 0).stopped;
      // 在确认框打开期间模拟另一端签到。旧方案必须被拒绝。
      Queue::checkIn(h, 1, 0, 1);
      if (!click(*box, "确认停诊")) box->reject();
      return;
    }
  });
  CHECK(click(w, "设为停诊"));
  CHECK(previewVerified && !h.scheduleAt(0, today, 0).stopped && h.visits.checkedIn[1] && !h.visits.serial);
  QTimer::singleShot(60, &w, []() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* box = qobject_cast<QDialog*>(top);
      if (box && box->isVisible() && box->objectName() == "stopPreview") {
        shot(*box, "preview");
        if (!click(*box, "确认停诊")) box->reject();
        return;
      }
    }
  });
  CHECK(click(w, "设为停诊"));
  CHECK(h.scheduleAt(0, today, 0).stopped && h.bookings[0].status == FINISHED && h.visits.notices.size() == 1);
  CHECK(h.bookings.size() == 2 && h.bookings[1].status == STOPPED_PENDING && !h.visits.checkedIn[1] &&
        h.remaining(h.findDoctor("D3"), today, 0) == 9);
  CHECK(click(w, "恢复出诊") && !h.scheduleAt(0, today, 0).stopped);
  auto* weeks = w.findChild<QComboBox*>("scheduleWeeks");
  auto* view = w.findChild<QComboBox*>("scheduleViewMode");
  CHECK(weeks && view && weeks->count() == 4);
  weeks->setCurrentIndex(1);
  weeks->activated(1);
  CHECK(grid->horizontalHeaderItem(0)->text() == dayText(today + 7));
  view->setCurrentIndex(1);
  QTableWidget* deptGrid = nullptr;
  for (auto* table : w.findChildren<QTableWidget*>())
    if (table->isVisible() && table->columnCount() == 1 + kMaxDay * 2) deptGrid = table;
  CHECK(deptGrid && deptGrid->item(0, 1)->data(Qt::UserRole + 1).toInt() == today + 7);
  deptGrid->cellClicked(0, 1);
  QTimer::singleShot(60, &w, []() {
    if (auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
      dialog->setIntValue(17);
      dialog->accept();
    }
  });
  CHECK(click(w, "调整号源") && h.scheduleAt(0, today + 7, 0).quota == 17 &&
        h.scheduleAt(0, today, 0).quota == 15);
  weeks->setCurrentIndex(0);
  weeks->activated(0);
  w.switchPage(PAGE_REGISTRY);
  bool registered = false;
  QTimer::singleShot(50, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* dlg = qobject_cast<QDialog*>(top);
      if (!dlg || !dlg->isVisible()) continue;
      auto fields = dlg->findChildren<QLineEdit*>();
      if (fields.size() < 2) { dlg->reject(); return; }
      fields.at(1)->setText("示例医生");
      registered = true;
      dlg->accept();
      return;
    }
  });
  CHECK(click(w, "新增医生") && registered && h.doctors.size() == 37);
  CHECK(click(w, "为选中医生排班") && w.currentPage() == PAGE_SCHEDULE);
  grid->cellClicked(0, 0);
  QTimer::singleShot(50, &w, []() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* dlg = qobject_cast<QInputDialog*>(top);
      if (dlg && dlg->isVisible()) { dlg->setIntValue(5); dlg->accept(); return; }
    }
  });
  CHECK(click(w, "新增排班") && h.remaining(36, today, 0) == 5);
  w.switchPage(PAGE_ABOUT);
  CHECK(shot(w, "overview"));
  CHECK(Health::check(h).ok());
  return 0;
}

static int doctorFlow(MainWindow& w) {
  auto& h = db();
  const int today = ClinicCalendar::today();
  const int doctor = h.findDoctor("D1"), other = h.findDoctor("D3");
  CHECK(doctor >= 0 && other >= 0 && staffDoctorId(h) == doctor);
  auto* period = w.findChild<QComboBox*>("queuePeriod");
  CHECK(w.currentPage() == PAGE_QUEUE && period && period->count() == 2);
  for (int page : {PAGE_REGISTRY, PAGE_ABOUT, PAGE_SCHEDULE, PAGE_MANAGE, PAGE_BOOK}) {
    w.switchPage(page);
    CHECK(w.currentPage() == PAGE_QUEUE);
  }
  auto* status = w.findChild<QLabel*>("sharedStatus");
  CHECK(status && !status->text().contains("患者 12"));

  const auto own = BookingOps::create(h, 0, doctor, today, 0);
  const auto outside = BookingOps::create(h, 1, other, today, 0);
  CHECK(own.result == BookingOps::OK && outside.result == BookingOps::OK);
  state().doctor = other;  // 管理端使用的选项不影响医生端的权限。
  w.switchPage(PAGE_QUEUE);
  bool ownOnly = false;
  QTimer::singleShot(60, &w, [&]() {
    auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
    if (!dialog) return;
    const auto items = dialog->comboBoxItems();
    ownOnly = items.size() == 1 && items.first().contains(QString::fromUtf8(own.booking.ticket));
    if (ownOnly) dialog->accept();
    else dialog->reject();
  });
  CHECK(click(w, "患者签到") && ownOnly && h.visits.checkedIn[own.index] &&
        !h.visits.checkedIn[outside.index]);
  CHECK(Queue::checkIn(h, 1, other, outside.index) == QUEUE_OK);
  w.switchPage(PAGE_QUEUE);
  auto* queue = w.findChild<QTableWidget*>("staffQueue");
  CHECK(queue && queue->rowCount() == 1 && queue->item(0, 1)->text() == patientName(h, 0));
  CHECK(click(w, "叫下一位") && shot(w, "doctor-session"));
  CHECK(click(w, "过号处理") && click(w, "过号处理"));
  CHECK(click(w, "叫下一位") && click(w, "就诊完成"));
  CHECK(h.bookings[own.index].status == FINISHED && h.bookings[outside.index].status == BOOKED &&
        h.waiting.size() == 1 && h.waiting.at(0).doctor == other && h.waiting.at(0).calledCount == 0);

  auto* nav = w.findChild<QListWidget*>("staffNavigation");
  CHECK(nav && nav->count() == 2 && nav->item(1)->text() == "我的排班");
  nav->setCurrentRow(1);
  CHECK(w.currentPage() == PAGE_CLINICIAN_ROSTER);
  auto* roster = w.findChild<QTableWidget*>("clinicianRoster");
  CHECK(roster && roster->item(0, 0)->text().contains("/ 15") &&
        roster->editTriggers() == QAbstractItemView::NoEditTriggers);
  CHECK(shot(w, "doctor-roster"));
  CHECK(click(w, "返回接诊队列") && w.currentPage() == PAGE_QUEUE &&
        queue->rowCount() == 1 && queue->item(0, 2)->text() == "已完成");
  CHECK(Health::check(h).ok());

  // 同一患者同一医生可跨班次、跨周预约，每个班次只处理自己的凭证。
  CHECK(ScheduleOps::setQuota(h, doctor, today, 1, 4, -1) == ScheduleOps::SAVED);
  const auto morning = BookingOps::create(h, 2, doctor, today, 0);
  const auto afternoon = BookingOps::create(h, 2, doctor, today, 1);
  const auto nextWeek = BookingOps::create(h, 2, doctor, today + 7, 0);
  CHECK(morning.result == BookingOps::OK && afternoon.result == BookingOps::OK &&
        nextWeek.result == BookingOps::OK && h.remaining(doctor, today + 7, 0) == 14 &&
        h.remaining(doctor, today, 0) == 13 && !h.hasSchedule(doctor, today + 7, 1));
  CHECK(BookingOps::create(h, 2, other, today + 7, 0).result == BookingOps::CONFLICT);
  CHECK(Queue::checkIn(h, 2, doctor, nextWeek.index) == QUEUE_WRONG_DAY);
  CHECK(BookingOps::cancel(h, 2, nextWeek.booking.ticket, -1, /*allowDated=*/false).result == BookingOps::NOT_FOUND);
  CHECK(Queue::checkIn(h, 2, doctor, morning.index) == QUEUE_OK &&
        Queue::checkIn(h, 2, doctor, afternoon.index) == QUEUE_OK);
  period->setCurrentIndex(1);
  period->activated(1);
  CHECK(queue->rowCount() == 1 && queue->item(0, 3)->text() == QString::fromUtf8(afternoon.booking.ticket));
  CHECK(click(w, "叫下一位") && click(w, "就诊完成") &&
        h.bookings[afternoon.index].status == FINISHED && h.bookings[morning.index].status == BOOKED &&
        h.bookings[nextWeek.index].status == BOOKED && h.visits.checkedIn[morning.index]);
  CHECK(BookingOps::cancel(h, 2, morning.booking.ticket).result == BookingOps::OK &&
        Queue::waitingFor(h, morning.index) == nullptr && h.slot(0, 0, 0).booked == 0);

  const auto serving = BookingOps::create(h, 3, doctor, today, 0);
  const auto waiting = BookingOps::create(h, 4, doctor, today, 0);
  const auto pending = BookingOps::create(h, 5, doctor, today, 0);
  CHECK(serving.result == BookingOps::OK && waiting.result == BookingOps::OK && pending.result == BookingOps::OK);
  CHECK(Queue::checkIn(h, 3, doctor, serving.index) == QUEUE_OK &&
        Queue::checkIn(h, 4, doctor, waiting.index) == QUEUE_OK);
  period->setCurrentIndex(0);
  period->activated(0);
  CHECK(click(w, "叫下一位") && queue->rowCount() == 4 && shot(w, "doctor-session"));
  CHECK(queue->item(0, 2)->text().contains("接诊中") && queue->item(1, 2)->text() == "候诊" &&
        queue->item(2, 2)->text() == "待签到" && queue->item(3, 2)->text() == "已完成");
  return 0;
}

template <class Ready>
static bool until(Ready ready, int timeout = 5500) {
  QElapsedTimer elapsed;
  elapsed.start();
  do {
    if (ready()) return true;
    QEventLoop loop;
    QTimer::singleShot(75, &loop, &QEventLoop::quit);
    loop.exec();
  } while (elapsed.elapsed() < timeout);
  return ready();
}

// 三个独立 Qt 进程在同一份样例上运行。跨端状态变化由生产定时器刷新。
static int patientHandoff(MainWindow& w, const QString& path) {
  auto& h = db();
  const int from = h.findDoctor("D1"), to = h.findDoctor("D3");
  state().jumpToBooking = true;
  state().jumpDoctor = from;
  state().jumpDay = ClinicCalendar::today();
  state().jumpSlot = 0;
  w.switchPage(PAGE_BOOK);
  QTimer::singleShot(60, &w, []() {
    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->accept();
  });
  CHECK(click(w, "确认预约") && h.bookings.size() == 1 &&
        h.bookings[0].day == ClinicCalendar::today());
  w.switchPage(PAGE_QUEUE);
  CHECK(click(w, "签到排队"));
  auto* notice = w.findChild<QPushButton*>("noticeButton");
  auto* called = w.findChild<QPushButton*>("calledButton");
  auto* tickets = w.findChild<QTableWidget*>("patientQueueTickets");
  CHECK(notice && called && tickets);
  CHECK(until([&]() {
    return notice->text().contains("(1)") && tickets->item(0, 1) &&
           tickets->item(0, 1)->text().contains(doctorName(h, to)) &&
           tickets->item(0, 4)->text() == "未签到";
  }));
  CHECK(click(w, "签到排队"));
  CHECK(until([&]() { return called->isVisible() && called->text().contains(doctorName(h, to)); }));
  QFile seen(path + "/patient-saw-call");
  CHECK(seen.open(QIODevice::WriteOnly));
  seen.close();
  CHECK(until([&]() { return tickets->item(0, 4) && tickets->item(0, 4)->text() == "已完成"; }));
  return 0;
}

static int doctorHandoff(MainWindow& w, const QString& path) {
  w.switchPage(PAGE_CLINICIAN_ROSTER);
  auto* roster = w.findChild<QTableWidget*>("clinicianRoster");
  CHECK(roster && until([&]() { return roster->item(0, 0)->text().contains("1 / 9"); }));
  CHECK(click(w, "返回接诊队列"));
  auto* queue = w.findChild<QTableWidget*>("staffQueue");
  CHECK(queue && until([&]() { return queue->rowCount() == 1 && queue->item(0, 2)->text() == "候诊"; }));
  CHECK(click(w, "叫下一位"));
  CHECK(until([&]() { return QFile::exists(path + "/patient-saw-call"); }));
  CHECK(click(w, "就诊完成"));
  return 0;
}

static int threeRoleFlow(MainWindow& w, const QString& path) {
  QProcess patient, doctor;
  const QString bin = QCoreApplication::applicationDirPath();
  patient.start(bin + "/patient_check.exe", {"--handoff", path});
  doctor.start(bin + "/doctor_check.exe", {"--handoff", path});
  CHECK(patient.waitForStarted() && doctor.waitForStarted());

  auto& h = db();
  auto* status = w.findChild<QLabel*>("sharedStatus");
  CHECK(status && until([&]() {
    shared::Lock lock;
    return h.bookings.size() == 1 && h.visits.checkedIn[0] &&
           status->text().contains("医生端") && status->text().contains("患者端");
  }));
  w.switchPage(PAGE_SCHEDULE);
  QTableWidget* grid = nullptr;
  for (auto* table : w.findChildren<QTableWidget*>())
    if (table->isVisible() && table->rowCount() == 2 && table->columnCount() == 7) grid = table;
  CHECK(grid);
  grid->cellClicked(0, 0);
  QTimer::singleShot(60, &w, [&]() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog) return;
    auto* choices = dialog->findChild<QComboBox*>();
    const int index = choices ? choices->findData(h.findDoctor("D3")) : -1;
    if (index < 0) { dialog->reject(); return; }
    choices->setCurrentIndex(index);
    dialog->accept();
  });
  CHECK(click(w, "换班"));
  CHECK(until([&]() { return patient.state() == QProcess::NotRunning && doctor.state() == QProcess::NotRunning; }));
  std::printf("%s%s", patient.readAllStandardOutput().constData(), doctor.readAllStandardOutput().constData());
  CHECK(patient.exitStatus() == QProcess::NormalExit && patient.exitCode() == 0 &&
        doctor.exitStatus() == QProcess::NormalExit && doctor.exitCode() == 0);
  CHECK(h.bookings[0].status == FINISHED && h.bookings[0].doctor == h.findDoctor("D3") &&
        h.visits.notices.size() == 1 && shared::opFillCount() >= 6 && Health::check(h).ok());
  std::printf("[PASS] concurrent three-role handoff\n");
  return 0;
}

static bool markClockCheck(const QString& path, const QString& name) {
  QFile file(path + "/" + name);
  return file.open(QIODevice::WriteOnly);
}

static bool clockShows(QWidget& w, int day, int period) {
  const auto* label = w.findChild<QLabel*>("demoClockLabel");
  return label && label->text().contains(timeText(day, period));
}

static bool changeClock(MainWindow& w, int day, int period, bool screenshot = false) {
  bool done = false;
  QTimer::singleShot(60, &w, [&]() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog || dialog->objectName() != "demoClockDialog") return;
    auto* date = dialog->findChild<QDateEdit*>("demoDateInput");
    auto* shift = dialog->findChild<QComboBox*>("demoPeriodInput");
    if (day == 0) {
      done = click(*dialog, "恢复本机时间");
    } else if (date && shift) {
      date->setDate(clinicDate(day));
      shift->setCurrentIndex(period);
      if (screenshot && (!click(*dialog, "后一班") || date->date() != clinicDate(day + 1) ||
                         shift->currentIndex() != 0 || !click(*dialog, "前一班") ||
                         date->date() != clinicDate(day) || shift->currentIndex() != period ||
                         !shot(*dialog, "demo-clock"))) {
        dialog->reject();
        return;
      }
      done = click(*dialog, "应用到三端");
    }
    if (!done) dialog->reject();
  });
  return click(w, "演示时钟") && done;
}

static int clockPatient(MainWindow& w, const QString& path) {
  auto& h = db();
  const int day = ClinicCalendar::localDay() + 1, patient = state().patient, doctor = h.findDoctor("D1");
  CHECK(!w.findChild<QPushButton*>("demoClockControl") && !shared::setDemoTime(day, 1));
  const auto booking = BookingOps::create(h, patient, doctor, day, 1);
  CHECK(booking.result == BookingOps::OK);
  w.switchPage(PAGE_QUEUE);
  const auto canCheckIn = [&]() {
    for (const auto* button : w.findChildren<QPushButton*>())
      if (button->text() == "签到排队") return button->isEnabled();
    return false;
  };
  CHECK(!canCheckIn() && Queue::checkIn(h, patient, doctor, booking.index) == QUEUE_WRONG_DAY);
  CHECK(markClockCheck(path, "booking-ready"));
  CHECK(until([&]() { return clockShows(w, day, 0); }) && !canCheckIn() &&
        Queue::checkIn(h, patient, doctor, booking.index) == QUEUE_WRONG_PERIOD);
  CHECK(markClockCheck(path, "morning-seen"));
  CHECK(until([&]() { return clockShows(w, day, 1) && canCheckIn(); }));
  CHECK(click(w, "签到排队") && h.visits.checkedIn[booking.index]);

  CHECK(until([&]() { return clockShows(w, day + ClinicCalendar::kDays, 1); }));
  CHECK(h.visits.checkedIn[booking.index] && markClockCheck(path, "jump-seen"));
  auto* called = w.findChild<QPushButton*>("calledButton");
  CHECK(called && until([&]() { return clockShows(w, day, 1) && called->isVisible(); }));
  CHECK(markClockCheck(path, "clock-call-seen"));
  auto* tickets = w.findChild<QTableWidget*>("patientQueueTickets");
  CHECK(tickets && until([&]() { return tickets->item(0, 4) && tickets->item(0, 4)->text() == "已完成"; }));
  return 0;
}

static int clockDoctor(MainWindow& w, const QString& path) {
  const int day = ClinicCalendar::localDay() + 1;
  CHECK(!w.findChild<QPushButton*>("demoClockControl") && !shared::setDemoTime(day, 1));
  auto* period = w.findChild<QComboBox*>("queuePeriod");
  auto* queue = w.findChild<QTableWidget*>("staffQueue");
  CHECK(period && queue && until([&]() {
    return QFile::exists(path + "/clock-returned") && clockShows(w, day, 1) && !period->isEnabled() &&
           period->currentIndex() == 1 && queue->item(0, 2) && queue->item(0, 2)->text() == "候诊";
  }, 12000));
  CHECK(click(w, "叫下一位"));
  CHECK(until([&]() { return QFile::exists(path + "/clock-call-seen"); }));
  CHECK(click(w, "就诊完成"));
  return 0;
}

static int demoClockFlow(MainWindow& w, const QString& path) {
  CHECK(shared::demoClockAvailable() && shared::demoClockKey() == 0);
  QProcess patient, doctor;
  const QString bin = QCoreApplication::applicationDirPath();
  patient.start(bin + "/patient_check.exe", {"--clock-client", path});
  doctor.start(bin + "/doctor_check.exe", {"--clock-client", path});
  CHECK(patient.waitForStarted() && doctor.waitForStarted());

  auto& h = db();
  const int day = ClinicCalendar::localDay() + 1, doc = h.findDoctor("D1");
  CHECK(until([&]() { return QFile::exists(path + "/booking-ready") && shared::alivePeers() == 2; }));
  CHECK(ScheduleOps::setQuota(h, doc, day, 1, 8, h.scheduleAt(doc, day, 1).version) == ScheduleOps::SAVED);
  CHECK(changeClock(w, day, 0));
  CHECK(until([&]() { return QFile::exists(path + "/morning-seen"); }));

  CHECK(changeClock(w, day, 1, true) && clockShows(w, day, 1));
  CHECK(until([&]() { shared::Lock lock; return h.visits.checkedIn[0]; }));
  const int future = day + ClinicCalendar::kDays;
  CHECK(changeClock(w, future, 1));
  CHECK(until([&]() { return QFile::exists(path + "/jump-seen"); }));
  CHECK(ScheduleOps::setQuota(h, doc, future, 1, 7, h.scheduleAt(doc, future, 1).version) == ScheduleOps::SAVED);
  CHECK(h.scheduleAt(doc, day, 1).quota == 8 && h.scheduleAt(doc, future, 1).quota == 7 && h.visits.checkedIn[0]);

  CHECK(changeClock(w, day, 1) && markClockCheck(path, "clock-returned"));
  CHECK(until([&]() { return patient.state() == QProcess::NotRunning && doctor.state() == QProcess::NotRunning; }));
  std::printf("%s%s", patient.readAllStandardOutput().constData(), doctor.readAllStandardOutput().constData());
  CHECK(patient.exitStatus() == QProcess::NormalExit && patient.exitCode() == 0 &&
        doctor.exitStatus() == QProcess::NormalExit && doctor.exitCode() == 0);
  CHECK(h.bookings[0].status == FINISHED);
  // 本场演示改满日期槽时保留之前的日期，且时钟能随目录重新打开。
  for (int offset = 1; offset < ClinicCalendar::kDays - 1; ++offset) {
    const int target = day + offset;
    const auto slot = h.scheduleAt(doc, target, 1);
    CHECK(ScheduleOps::setQuota(h, doc, target, 1, 17, slot.assigned ? slot.version : -1) ==
          ScheduleOps::SAVED);
  }
  const int lastDay = day + ClinicCalendar::kDays - 1;
  const auto lastSlot = h.scheduleAt(doc, lastDay, 1);
  CHECK(ScheduleOps::setQuota(h, doc, lastDay, 1, 17, lastSlot.assigned ? lastSlot.version : -1) ==
        ScheduleOps::CALENDAR_FULL);
  CHECK(h.scheduleAt(doc, day, 1).quota == 8 && h.scheduleAt(doc, future, 1).quota == 7);
  shared::close();
  CHECK(shared::open(state().dataDir) && shared::join(sharedRole()) &&
        ClinicCalendar::today() == day && ClinicCalendar::demoPeriod() == 1);
  CHECK(changeClock(w, 0, -1) && shared::demoClockKey() == 0 &&
        ClinicCalendar::today() == ClinicCalendar::localDay() && Health::check(db()).ok());
  std::printf("[PASS] shared demo clock, shift cutoff, backward jump and reset\n");
  return 0;
}

static int migrationFlow(const QString& path, uint32_t version) {
  auto& h = db();
  const int today = ClinicCalendar::today();
  const int doctor = h.findDoctor("D1");
  const bool dated = version == 6;
  const auto history = BookingOps::create(h, 0, doctor, 0, 0);
  const auto booked = BookingOps::create(h, 1, doctor, dated ? today : 0, 0);
  const auto future = BookingOps::create(h, 2, doctor, dated ? today + 2 : 2, 0);
  CHECK(history.result == BookingOps::OK && booked.result == BookingOps::OK && future.result == BookingOps::OK);
  CHECK(Queue::checkIn(h, 0, doctor, history.index) == QUEUE_OK && Queue::finish(h, 0, doctor) == QUEUE_OK);
  CHECK(Queue::checkIn(h, 1, doctor, booked.index) == QUEUE_OK);
  if (!dated) CHECK(Queue::checkIn(h, 2, doctor, future.index) == QUEUE_OK);
  CHECK(StopClinic::apply(h, doctor, dated ? today + 4 : 4, 0) == 0);
  const size_t hospitalBytes = version == 4 ? offsetof(Hospital, visits) :
      version == 5 ? offsetof(Hospital, datedVisits) : sizeof(Hospital);
  const shared::Header header{shared::kMagic, version, static_cast<uint32_t>(hospitalBytes), 1,
                              shared::generation(), static_cast<uint32_t>(shared::opFillCount())};
  QByteArray bytes(reinterpret_cast<const char*>(&header), sizeof(header));
  bytes.append(reinterpret_cast<const char*>(&h), hospitalBytes);
  bytes.append(reinterpret_cast<const char*>(shared::opEntries()), sizeof(shared::Block::ops));
  const shared::PeerSlot peers[shared::kMaxPeers]{};
  bytes.append(reinterpret_cast<const char*>(peers), sizeof(peers));
  shared::close();

  QFile stateFile(path + "/state.bin");
  CHECK(stateFile.open(QIODevice::WriteOnly | QIODevice::Truncate) && stateFile.write(bytes) == bytes.size());
  stateFile.close();
  CHECK(shared::open(state().dataDir));
  CHECK(db().bookings.size() == 3 && db().bookings[history.index].day == 0 &&
        db().bookings[history.index].status == FINISHED && db().bookings[booked.index].day == today &&
        db().bookings[future.index].day == today + 2 && Queue::waitingFor(db(), booked.index) &&
        !db().visits.checkedIn[future.index] && db().waiting.size() == 1 &&
        db().scheduleAt(doctor, today + 4, 0).stopped && !db().scheduleAt(doctor, today + 11, 0).stopped &&
        shared::opFillCount() == static_cast<int>(header.opSeq) && Health::check(db()).ok());
  shared::close();
  CHECK(shared::open(state().dataDir) && db().bookings[future.index].day == today + 2);
  shared::close();
  std::printf("[PASS] state v%u to v%u, dated bookings, history, queue and audit\n", version, shared::kLayoutVersion);
  return 0;
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  ClinicCalendar::testDay = static_cast<int>(QDate(1970, 1, 1).daysTo(QDate(2026, 12, 14))) +
                            ClinicCalendar::kFirstDate;
  InvisibleWindows filter;
  app.installEventFilter(&filter);
  QApplication::setStyle("Fusion");
  applyTheme(app);
  QTimer::singleShot(20000, &app, []() { qFatal("UI timeout waiting for a dialog"); });
  const auto args = app.arguments();
  const bool clockClient = args.size() == 3 && args[1] == "--clock-client";
  const bool handoff = clockClient || (args.size() == 3 && args[1] == "--handoff");
  const bool demoClock = isAdmin() && args.contains("--demo-clock");
  QTemporaryDir dir("build/ui-check-XXXXXX");
  const QString path = handoff ? args[2] : QDir().relativeFilePath(dir.path());
  CHECK(dir.isValid() && QDir().mkpath("build/manual_shots"));
  if (handoff) {
    CHECK(!isAdmin() && path.startsWith("build/ui-check-") && !path.mid(6).contains('/'));
  } else {
    const auto files = QDir("_test/data").entryList({"*.txt"}, QDir::Files);
    CHECK(files.size() == 6);
    for (const auto& name : files) CHECK(QFile::copy("_test/data/" + name, dir.filePath(name)));
  }
  if (demoClock) {
    QFile marker(path + "/.hospital-demo");
    CHECK(marker.open(QIODevice::WriteOnly) && marker.write("hospital-demo-v1") == 16);
  }
  std::snprintf(state().dataDir, sizeof(state().dataDir), "%s", path.toLocal8Bit().constData());
  CHECK(shared::open(state().dataDir) && shared::join(sharedRole()));
  if (args.contains("--migrate-v4")) return migrationFlow(path, 4);
  if (args.contains("--migrate-v5")) return migrationFlow(path, 5);
  if (args.contains("--migrate-v6")) return migrationFlow(path, 6);
  if (isDoctor()) {
    LoginDialog login;
    login.show();
    auto* edit = login.findChild<QLineEdit*>("identityInput");
    CHECK(edit);
    edit->setText("INVALID-CODE");
    CHECK(click(login, "登录") && login.isVisible() && state().staffDoctorCode.isEmpty());
    edit->setText(handoff && !clockClient ? "D3" : "D1");
    CHECK(click(login, "登录") && login.result() == QDialog::Accepted);
  }
  if (isPatient()) {
    LoginDialog login;
    login.show();
    auto* edit = login.findChild<QLineEdit*>();
    CHECK(edit);
    edit->setText("张伟");
    CHECK(click(login, "登录") && state().loggedIn && state().patient == 0);
  }
  MainWindow w;
  w.show();
  w.afterLoad();
  QApplication::processEvents();
  int result = 0;
  if (clockClient) result = isDoctor() ? clockDoctor(w, path) : clockPatient(w, path);
  else if (demoClock) result = demoClockFlow(w, path);
  else if (handoff) result = isDoctor() ? doctorHandoff(w, path) : patientHandoff(w, path);
  else if (isAdmin()) result = args.contains("--roles") ? threeRoleFlow(w, path) : adminFlow(w);
  else if (isDoctor()) result = doctorFlow(w);
  else result = patientFlow(w) || liveUpdatesFlow(w);
  if (!result) std::printf("[PASS] %s: %d UI checks\n", roleName(), checks);
  return result;
}
