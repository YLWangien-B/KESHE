// 测试入口与产品分离。使用 Qt 控件和真实信号槽，在独立的六文件样本上完成患者、管理两条流程。
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>

#include "floor_plan.h"
#include "login_dialog.h"
#include "symptom_text.h"
#include "qt_app.h"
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
  keywords->setPlainText("有点发烧但不咳嗽、胸闷，可能头疼，嗓子也疼");
  // DeepSeek 提供的否定并列、口语和不确定词用例。
  CHECK(click(w, "提取症状"));
  auto* extraction = w.findChild<QLabel*>("extractionSummary");
  CHECK(extraction && extraction->text().contains("描述为没有  咳嗽、胸闷") &&
        extraction->text().contains("请手动确认  头痛"));
  QStringList picked;
  for (auto* box : w.findChildren<QCheckBox*>())
    if (box->isVisible() && box->isChecked()) picked << box->text();
  CHECK(picked == QStringList({"发热", "咽痛"}));
  keywords->setPlainText("嗓子疼，老咳，咳嗽，那个词");
  CHECK(click(w, "提取症状") && extraction->text().contains("未识别  那个词"));
  CHECK(extraction->text().contains("已匹配  咽痛、咳嗽"));
  const auto repeat = matchSymptomText(h.symptomGraph, "无发烧和咳嗽，但喉咙疼，发热");
  CHECK(repeat.present.size() == 1 && repeat.uncertain.contains("发热") && repeat.excluded.contains("咳嗽"));
  const auto negation = matchSymptomText(h.symptomGraph, "没发烧，就是有点头疼");
  CHECK(negation.present.size() == 1 && negation.present[0] == h.symptomGraph.findSymptom("头痛"));
  const auto absent = matchSymptomText(h.symptomGraph, "发烧也没有，未出现明显胸闷");
  CHECK(absent.present.isEmpty() && absent.excluded.size() == 2);
  keywords->setPlainText("发热 咳嗽 咳痰 胸闷 心悸 气短 头晕 头痛 腹痛");
  CHECK(click(w, "提取症状") && extraction->text().contains("超过上限  腹痛"));
  CHECK(click(w, "清空"));
  keywords->setPlainText("有点发烧但不咳嗽、胸闷，可能头疼，嗓子也疼");
  CHECK(click(w, "开始导诊"));
  auto* results = w.findChild<QTableWidget*>("triageResults");
  CHECK(results && results->rowCount() == 0);
  CHECK(click(w, "开始导诊") && results->rowCount() > 0);
  CHECK(shot(w, "triage-result"));
  CHECK(click(w, "去预约该科室") && w.currentPage() == PAGE_BOOK);
  w.switchPage(PAGE_HOME);
  CHECK(click(w, "心血管内科"));
  CHECK(w.currentPage() == PAGE_BOOK && state().day == 0 && state().slot == 0);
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
  CHECK(click(w, "签到排队") && h.visits.checkedIn[0]);
  CHECK(shot(w, "checked-in"));
  w.switchPage(PAGE_HOME);
  int patient = -1;
  CHECK(Queue::callNext(h, doc, patient) == QUEUE_OK && patient == state().patient);
  poll();
  CHECK(shot(w, "called"));
  CHECK(click(w, "已叫到你") && w.currentPage() == PAGE_QUEUE);
  const int other = doc == h.findDoctor("D1") ? h.findDoctor("D3") : h.findDoctor("D1");
  CHECK(Shift::transfer(h, doc, 0, 0, other).moved == 1 && !h.visits.checkedIn[0]);
  CHECK(StopClinic::applyAndReschedule(h, other, 0, 0).rescheduled == 1);
  poll();
  auto* called = w.findChild<QPushButton*>("calledButton");
  CHECK(called && !called->isVisible());
  auto* notify = w.findChild<QPushButton*>("noticeButton");
  CHECK(notify && notify->text().contains("(2)"));
  bool notices = false;
  QTimer::singleShot(60, &w, [&]() {
    for (auto* top : QApplication::topLevelWidgets()) {
      auto* dialog = qobject_cast<QDialog*>(top);
      if (!dialog || !dialog->isVisible()) continue;
      auto* list = dialog->findChild<QListWidget*>();
      notices = list && list->count() == 2 && list->item(0)->text().contains("停诊改约") &&
                list->item(1)->text().contains("医生换班") && shot(*dialog, "notice");
      if (notices) {
        list->setCurrentRow(1);
        notices = shot(*dialog, "shift");
      }
      if (!click(*dialog, "全部标为已读")) dialog->reject();
      return;
    }
  });
  notify->click();
  CHECK(notices && h.visits.readThrough[state().patient] == 2 && notify->text() == "预约提醒");
  CHECK(Health::check(h).ok());
  return 0;
}

static int adminFlow(MainWindow& w) {
  auto& h = db();
  CHECK(w.currentPage() == PAGE_QUEUE);
  w.switchPage(PAGE_BOOK);
  CHECK(w.currentPage() == PAGE_QUEUE);
  CHECK(BookingOps::create(h, 0, 0, 0, 0).result == BookingOps::OK);
  CHECK(Queue::checkIn(h, 0, 0, 0) == QUEUE_OK);
  w.switchPage(PAGE_QUEUE);
  CHECK(click(w, "叫下一位"));
  CHECK(shot(w, "queue-admin"));
  CHECK(click(w, "就诊完成") && h.bookings[0].status == FINISHED);
  CHECK(BookingOps::create(h, 1, 0, 0, 0).result == BookingOps::OK);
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
                        list->item(0)->text().contains("TK0003") &&
                        shared::opFillCount() == auditBefore && !h.visits.serial && !h.slot(0, 0, 0).stopped;
      // 在确认框打开期间模拟另一端签到。旧方案必须被拒绝。
      Queue::checkIn(h, 1, 0, 1);
      if (!click(*box, "确认停诊")) box->reject();
      return;
    }
  });
  CHECK(click(w, "设为停诊"));
  CHECK(previewVerified && !h.slot(0, 0, 0).stopped && h.visits.checkedIn[1] && !h.visits.serial);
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
  CHECK(h.slot(0, 0, 0).stopped && h.bookings[0].status == FINISHED && h.visits.notices.size() == 1);
  CHECK(click(w, "恢复出诊") && !h.slot(0, 0, 0).stopped);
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
  CHECK(click(w, "新增排班") && h.remaining(36, 0, 0) == 5);
  w.switchPage(PAGE_ABOUT);
  CHECK(shot(w, "overview"));
  CHECK(Health::check(h).ok());
  return 0;
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  InvisibleWindows filter;
  app.installEventFilter(&filter);
  QApplication::setStyle("Fusion");
  applyTheme(app);
  QTimer::singleShot(20000, &app, []() { qFatal("UI timeout waiting for a dialog"); });
  QTemporaryDir dir("build/ui-check-XXXXXX");
  CHECK(dir.isValid() && QDir().mkpath("build/manual_shots"));
  const auto files = QDir("_test/data").entryList({"*.txt"}, QDir::Files);
  CHECK(files.size() == 6);
  for (const auto& name : files) CHECK(QFile::copy("_test/data/" + name, dir.filePath(name)));
  const auto path = QDir().relativeFilePath(dir.path()).toLocal8Bit();
  std::snprintf(state().dataDir, sizeof(state().dataDir), "%s", path.constData());
  CHECK(shared::open(state().dataDir) && shared::join(isPatient() ? shared::ROLE_PATIENT : shared::ROLE_ADMIN));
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
  const int result = isPatient() ? patientFlow(w) : adminFlow(w);
  if (!result) std::printf("[PASS] %s: %d UI checks\n", roleName(), checks);
  return result;
}
