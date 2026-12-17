/* =============================================================================
 *  qt_app.cpp  —  主窗口实现
 *
 *  导航设计（见 qt_app.h 的说明）：
 *    患者端 = 手机 App：底部 5 个标签，组内用二级标签
 *    管理端 = 按实际就诊流程的 5 个分页
 * ========================================================================== */
#include "qt_app.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QAction>
#include <QSizePolicy>
#include "service_extra.h"
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QDockWidget>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>

#include "load.h"
#include "qt_common.h"
#include "qt_role.h"
#include "qt_widgets.h"
#include "shared_db.h"
#include "service_queue.h"

#include "page_about.h"
#include "page_booking.h"
#include "page_clinician.h"
#include "page_doctor.h"
#include "page_home.h"
#include "page_manage.h"
#include "page_queue.h"
#include "page_registry.h"
#include "page_route.h"
#include "page_schedule.h"
#include "page_triage.h"

namespace qt {

namespace {
// 患者端底部标签栏的按钮样式：大、平、选中高亮 —— 照着手机 App 的感觉做
const char* kBottomBarStyle =
    "QPushButton{"
    "  border:none; border-top:2px solid transparent; background:transparent;"
    "  color:#43574c; font-size:14px; padding:6px 2px;"
    "}"
    "QPushButton:hover{ background:#f0f4ef; }"
    "QPushButton:checked{"
    "  color:#244f3d; border-top:2px solid #285d48; background:#ebf2ec; font-weight:bold;"
    "}";
}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle(QStringLiteral("医院门诊预约与智能导诊系统 —— ") +
                 QString::fromUtf8(roleName()));
  resize(isPatient() ? 1080 : 1220, 740);

  stack_ = new QStackedWidget(this);

  buildPages();   // 先建页面（页面构造时会读 db()），并把它们分好组
  buildMenus();
  buildToolBar();
  if (isPatient())
    buildPatientNav();   // 底部标签栏（手机 App 模式）
  else
    buildAdminNav();     // 左侧流程导航
  buildLogDock();
  buildStatusBar();

  // 任何页面调 notifier().xxx() 都会走到这里：写日志 + 更新状态栏
  connect(&notifier(), &Notifier::notified, this, &MainWindow::onNotice);

  if (!groups_.isEmpty()) switchPage(groups_.first().first());
  updateStatusSummary();

  // ---- 定时轮询共享区的写计数：另一端改了数据就刷新当前页 ----
  lastClinicDay_ = ClinicCalendar::today();
  Queue::expirePast(db());
  lastGeneration_ = shared::generation();
  updateNotices();
  pollTimer_ = new QTimer(this);
  connect(pollTimer_, &QTimer::timeout, this, [this]() {
    shared::beat();  // 顺便报心跳，让另一端知道本进程还活着

    const int clinicDay = ClinicCalendar::today();
    const bool dayChanged = clinicDay != lastClinicDay_;
    if (dayChanged) Queue::expirePast(db());
    const uint32_t g = shared::generation();
    updateStatusSummary();
    if (g == lastGeneration_ && !dayChanged) return;
    if (QApplication::activeModalWidget()) {
      if (noticeDialogCall_) updateNotices();
      return;
    }
    lastClinicDay_ = clinicDay;
    lastGeneration_ = g;
    const int page = currentPage();
    if (page >= 0 && pages_.size() > page && pages_[page] != nullptr) {
      pages_[page]->refreshPage();
    }
    updateNotices();
  });
  pollTimer_->start(700);
}

MainWindow::~MainWindow() {
  // 主动清掉心跳槽：另一端/下一次启动就能立刻看出「本进程是正常退出」而不是崩溃
  shared::leave();
  shared::close();
}

// =============================================================================
//  页面与分组
// =============================================================================
void MainWindow::buildPages() {
  // pages_ 的下标就是 Page 枚举，本角色用不到的页面留 nullptr。
  pages_ = QVector<PageBase*>(PAGE_COUNT, nullptr);
  if (pageEnabled(PAGE_HOME)) pages_[PAGE_HOME] = new HomePage(this);
  if (pageEnabled(PAGE_TRIAGE)) pages_[PAGE_TRIAGE] = new TriagePage(this);
  if (pageEnabled(PAGE_DOCTOR)) pages_[PAGE_DOCTOR] = new DoctorPage(this);
  if (pageEnabled(PAGE_BOOK)) pages_[PAGE_BOOK] = new BookingPage(this);
  if (pageEnabled(PAGE_MANAGE)) pages_[PAGE_MANAGE] = new ManagePage(this);
  if (pageEnabled(PAGE_SCHEDULE)) pages_[PAGE_SCHEDULE] = new SchedulePage(this);
  if (pageEnabled(PAGE_ROUTE)) pages_[PAGE_ROUTE] = new RoutePage(this);
  if (pageEnabled(PAGE_QUEUE)) pages_[PAGE_QUEUE] = new QueuePage(this);
  if (pageEnabled(PAGE_REGISTRY)) pages_[PAGE_REGISTRY] = new RegistryPage(this);
  if (pageEnabled(PAGE_ABOUT)) pages_[PAGE_ABOUT] = new AboutPage(this);
  if (pageEnabled(PAGE_CLINICIAN_ROSTER)) pages_[PAGE_CLINICIAN_ROSTER] = new ClinicianRosterPage(this);

  groups_.clear();
  groupLabels_.clear();
  groupTabs_.clear();

  // 登记一个分页：组内 1 页就直接进栈，多页则套一层 QTabWidget 做二级标签。
  auto addGroup = [this](const char* label, const QVector<int>& want) {
    QVector<int> keep;
    for (int p : want)
      if (p >= 0 && p < PAGE_COUNT && pageEnabled(p) && pages_[p] != nullptr) keep.append(p);
    if (keep.isEmpty()) return;

    if (keep.size() == 1) {
      stack_->addWidget(pages_[keep.first()]);
      groupTabs_.append(nullptr);
    } else {
      auto* tabs = new QTabWidget(this);
      tabs->setDocumentMode(true);
      for (int p : keep) tabs->addTab(pages_[p], QString::fromUtf8(pageTitle(p)));
      stack_->addWidget(tabs);
      groupTabs_.append(tabs);

      // 用户点二级标签时：刷新该页并记住当前页
      const int gi = groups_.size();
      connect(tabs, &QTabWidget::currentChanged, this, [this, gi](int idx) {
        if (syncingNav_) return;
        if (gi < 0 || gi >= groups_.size() || idx < 0 || idx >= groups_[gi].size()) return;
        const int page = groups_[gi][idx];
        pages_[page]->refreshPage();
        currentPageIndex_ = page;
        if (statusPage_)
          statusPage_->setText(QStringLiteral("当前：") + QString::fromUtf8(pageTitle(page)));
      });
    }
    groups_.append(keep);
    groupLabels_.append(QString::fromUtf8(label));
  };

  if (isPatient()) {
    // 手机 App 的 5 个标签：先看"我的事"，再是工具，最后是"我的"
    addGroup("首页", {PAGE_HOME});
    addGroup("导诊", {PAGE_TRIAGE});
    addGroup("预约", {PAGE_BOOK, PAGE_DOCTOR});
    addGroup("候诊", {PAGE_QUEUE});
    addGroup("我的", {PAGE_MANAGE, PAGE_ROUTE});
  } else if (isDoctor()) {
    addGroup("接诊队列", {PAGE_QUEUE});
    addGroup("我的排班", {PAGE_CLINICIAN_ROSTER});
  } else {
    // 按实际就诊流程排列：来院 → 叫号 → 排班 → 患者 → 资源 → 系统
    addGroup("全院候诊", {PAGE_QUEUE});
    addGroup("排班管理", {PAGE_SCHEDULE});
    addGroup("患者服务", {PAGE_MANAGE, PAGE_REGISTRY});
    addGroup("资源导航", {PAGE_DOCTOR, PAGE_ROUTE});
    addGroup("系统数据", {PAGE_ABOUT});
  }
  Q_ASSERT(!groups_.isEmpty());
}

// =============================================================================
//  切页
// =============================================================================
void MainWindow::showVisitRoute(int index) {
  const auto& h = db();
  auto& st = state();
  if (index < 0 || index >= h.bookings.size()) return;
  const Booking& b = h.bookings[index];
  if (b.status != BOOKED || b.patient != st.patient) { onRefreshCurrentPage(); return; }
  const int room = h.doctors[b.doctor].room;
  if (room < 0 || room >= h.rooms.size()) { notifier().warn(QStringLiteral("该医生尚未分配诊室")); return; }
  const int entrance = h.findRoom("RA100");
  st.routeFrom = entrance >= 0 ? entrance : 0;
  st.routeTo = room;
  st.jumpToRoom = true;
  st.routeValid = false;
  switchPage(PAGE_ROUTE);
}

void MainWindow::switchPage(int page) {
  if (page < 0 || page >= PAGE_COUNT) return;
  if (!pageEnabled(page) || pages_[page] == nullptr) return;

  int gi = -1, si = 0;
  for (int g = 0; g < groups_.size(); ++g) {
    const int k = groups_[g].indexOf(page);
    if (k >= 0) {
      gi = g;
      si = k;
      break;
    }
  }
  if (gi < 0) return;

  pages_[page]->refreshPage();  // Qt 是保留模式，切页必须重新读数据
  syncingNav_ = true;
  stack_->setCurrentIndex(gi);
  if (groupTabs_[gi] != nullptr) groupTabs_[gi]->setCurrentIndex(si);
  currentPageIndex_ = page;
  syncingNav_ = false;

  highlightNav(gi);
  if (noticeBanner_) updateNotices();

  if (statusPage_)
    statusPage_->setText(QStringLiteral("当前：") + QString::fromUtf8(pageTitle(page)));
}

void MainWindow::highlightNav(int groupIndex) {
  syncingNav_ = true;
  for (int b = 0; b < navButtons_.size(); ++b)
    navButtons_[b]->setChecked(b == groupIndex);
  if (nav_) nav_->setCurrentRow(groupIndex);
  syncingNav_ = false;
  if (groupIndex >= 0 && groupIndex < groupActions_.size() && groupActions_[groupIndex])
    groupActions_[groupIndex]->setChecked(true);
}

int MainWindow::currentPage() const {
  if (currentPageIndex_ >= 0) return currentPageIndex_;
  if (groups_.isEmpty() || groups_.first().isEmpty()) return PAGE_HOME;
  return groups_.first().first();
}

void MainWindow::afterLoad() {
  updateStatusSummary();
  // 患者端落在首页（一眼看清"下次什么时候来"），管理端落在今日候诊
  if (isPatient())
    switchPage(PAGE_HOME);
  else {
    resizeDocks({navDock_}, {174}, Qt::Horizontal);
    switchPage(PAGE_QUEUE);
  }
}

// =============================================================================
//  菜单栏
// =============================================================================
void MainWindow::buildMenus() {
  // ---- 文件 ----
  QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("文件(&F)"));

  if (isAdmin()) {
    QAction* reload = fileMenu->addAction(QStringLiteral("重新装载数据(&R)"));
    reload->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    connect(reload, &QAction::triggered, this, &MainWindow::onReloadData);
    fileMenu->addSeparator();
  }
  QAction* quit = fileMenu->addAction(QStringLiteral("退出(&Q)"));
  quit->setShortcut(QKeySequence::Quit);
  connect(quit, &QAction::triggered, this, &QWidget::close);

  // ---- 导航：列出本角色的分页，Ctrl+1..n 直达 ----
  QMenu* pageMenu = menuBar()->addMenu(QStringLiteral("导航(&N)"));
  auto* group = new QActionGroup(this);
  group->setExclusive(true);
  groupActions_.clear();
  for (int k = 0; k < groupLabels_.size(); ++k) {
    QAction* act = pageMenu->addAction(groupLabels_[k]);
    act->setCheckable(true);
    if (k < 9) act->setShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(k + 1)));
    group->addAction(act);
    groupActions_.append(act);
    const int gi = k;
    connect(act, &QAction::triggered, this, [this, gi]() { onNavGroup(gi); });
  }
  if (!groupActions_.isEmpty()) groupActions_.first()->setChecked(true);

  // ---- 视图：停靠窗口的显示开关由 Qt 自动加在菜单末尾 ----
  viewMenu_ = menuBar()->addMenu(QStringLiteral("视图(&V)"));

  // ---- 帮助 ----
  QMenu* helpMenu = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
  QAction* about = helpMenu->addAction(QStringLiteral("关于本程序(&A)"));
  connect(about, &QAction::triggered, this, &MainWindow::onShowAboutDialog);
}

// =============================================================================
//  工具栏
// =============================================================================
void MainWindow::buildToolBar() {
  QToolBar* bar = addToolBar(QStringLiteral("常用"));
  bar->setObjectName(QStringLiteral("mainToolBar"));
  bar->setMovable(false);
  bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

  QString heading = QStringLiteral("门诊管理");
  if (isPatient())
    heading = QStringLiteral("门诊服务  ·  %1").arg(patientName(db(), state().patient));
  if (isDoctor())
    heading = QStringLiteral("医生工作台  ·  %1").arg(doctorName(db(), staffDoctorId(db())));
  auto* brand = new QLabel(heading, bar);
  brand->setTextFormat(Qt::PlainText);
  brand->setStyleSheet(QStringLiteral("font-weight:600; font-size:16px; color:#214c39;"));
  bar->addWidget(brand);
  auto* spacer = new QWidget(bar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  bar->addWidget(spacer);
  if (shared::demoClockAvailable()) {
    demoClockLabel_ = new QLabel(bar);
    demoClockLabel_->setObjectName(QStringLiteral("demoClockLabel"));
    demoClockLabel_->setStyleSheet(QStringLiteral(
        "QLabel { color:#644923; background:#f6eddb; border:1px solid #e8d9b9;"
        " border-radius:4px; padding:5px 8px; }"));
    bar->addWidget(demoClockLabel_);
    if (isAdmin()) {
      auto* clock = new QPushButton(QStringLiteral("演示时钟…"), bar);
      clock->setObjectName(QStringLiteral("demoClockControl"));
      bar->addWidget(clock);
      connect(clock, &QPushButton::clicked, this, &MainWindow::onShowDemoClock);
    }
  }
  if (isPatient()) {
    calledBtn_ = new QPushButton(bar);
    calledBtn_->setObjectName(QStringLiteral("calledButton"));
    calledBtn_->setStyleSheet(QStringLiteral("QPushButton{background:#e0eee3;color:#214c39;font-weight:bold;}"));
    callAction_ = bar->addWidget(calledBtn_);
    callAction_->setVisible(false);
    connect(calledBtn_, &QPushButton::clicked, this, &MainWindow::openCalledVisit);
    noticeBtn_ = new QPushButton(QStringLiteral("预约提醒"), bar);
    noticeBtn_->setObjectName(QStringLiteral("noticeButton"));
    bar->addWidget(noticeBtn_);
    connect(noticeBtn_, &QPushButton::clicked, this, &MainWindow::showNotices);
  }

  QAction* refresh = bar->addAction(QStringLiteral("刷新当前页"));
  refresh->setShortcut(QKeySequence(QStringLiteral("F5")));
  connect(refresh, &QAction::triggered, this, &MainWindow::onRefreshCurrentPage);
}

// =============================================================================
//  患者端：底部标签栏（手机 App 模式）
// =============================================================================
void MainWindow::buildPatientNav() {
  bottomBar_ = new QWidget(this);
  bottomBar_->setObjectName(QStringLiteral("bottomBar"));
  bottomBar_->setStyleSheet(QStringLiteral(
      "#bottomBar{background:white;border-top:1px solid #d9e0d9;}"));

  auto* row = new QHBoxLayout(bottomBar_);
  row->setContentsMargins(4, 2, 4, 2);
  row->setSpacing(0);

  navButtons_.clear();
  for (int k = 0; k < groupLabels_.size(); ++k) {
    auto* b = new QPushButton(groupLabels_[k], bottomBar_);
    b->setCheckable(true);
    b->setAutoExclusive(true);
    b->setMinimumHeight(46);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    b->setStyleSheet(QString::fromLatin1(kBottomBarStyle));
    b->setCursor(Qt::PointingHandCursor);
    row->addWidget(b);
    navButtons_.append(b);
    const int gi = k;
    connect(b, &QPushButton::clicked, this, [this, gi]() { onNavGroup(gi); });
  }

  // 把页面栈和底部栏组合成中心控件
  auto* central = new QWidget(this);
  auto* v = new QVBoxLayout(central);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);
  noticeBanner_ = new QPushButton(central);
  noticeBanner_->setCursor(Qt::PointingHandCursor);
  noticeBanner_->setStyleSheet(QStringLiteral(
      "QPushButton{background:#fbefda;color:#64491f;border:none;text-align:left;"
      "padding:10px 20px;border-radius:0;font-weight:600;} QPushButton:hover{background:#f5e5c8;}"));
  noticeBanner_->hide();
  connect(noticeBanner_, &QPushButton::clicked, this, &MainWindow::showNotices);
  v->addWidget(noticeBanner_);
  v->addWidget(stack_, 1);
  v->addWidget(bottomBar_, 0);
  setCentralWidget(central);
}

// =============================================================================
//  管理端：左侧流程导航
// =============================================================================
void MainWindow::buildAdminNav() {
  navDock_ = new QDockWidget(QStringLiteral("工作台"), this);
  navDock_->setObjectName(QStringLiteral("navDock"));
  navDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

  nav_ = new QListWidget(navDock_);
  nav_->setObjectName(QStringLiteral("staffNavigation"));
  for (int k = 0; k < groupLabels_.size(); ++k) nav_->addItem(groupLabels_[k]);
  nav_->setCurrentRow(0);
  nav_->setMinimumWidth(155);
  navDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
  nav_->setStyleSheet(QStringLiteral(
      "QListWidget{border:none;background:#ecefe9;color:#304339;font-size:14px;}"
      "QListWidget::item{padding:12px 14px;border-left:3px solid transparent;}"
      "QListWidget::item:selected{background:#dce9df;color:#214c39;"
      "border-left:3px solid #34654f;}"));

  connect(nav_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (syncingNav_) return;
    onNavGroup(row);
  });

  navDock_->setWidget(nav_);
  addDockWidget(Qt::LeftDockWidgetArea, navDock_);
  viewMenu_->addAction(navDock_->toggleViewAction());

  setCentralWidget(stack_);
}

// =============================================================================
//  操作日志
// =============================================================================
void MainWindow::buildLogDock() {
  auto* dock = new QDockWidget(QStringLiteral("操作日志"), this);
  dock->setObjectName(QStringLiteral("logDock"));
  dock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::LeftDockWidgetArea |
                        Qt::RightDockWidgetArea);

  log_ = new QPlainTextEdit(dock);
  log_->setReadOnly(true);
  log_->setMaximumBlockCount(500);
  log_->setMinimumHeight(110);

  dock->setWidget(log_);
  addDockWidget(Qt::BottomDockWidgetArea, dock);
  viewMenu_->addAction(dock->toggleViewAction());
  dock->hide();
}

void MainWindow::buildStatusBar() {
  statusData_ = new QLabel(this);
  statusData_->setObjectName(QStringLiteral("sharedStatus"));
  statusPage_ = new QLabel(this);
  statusPage_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  statusPage_->setTextFormat(Qt::PlainText);
  statusData_->setTextFormat(Qt::PlainText);
  statusBar()->addWidget(statusData_);
  statusBar()->addPermanentWidget(statusPage_, 1);
}

// =============================================================================
//  槽
// =============================================================================
void MainWindow::onNavGroup(int groupIndex) {
  if (groupIndex < 0 || groupIndex >= groups_.size()) return;
  if (groups_[groupIndex].isEmpty()) return;
  switchPage(groups_[groupIndex].first());
}

void MainWindow::onReloadData() {
  if (!isAdmin()) return;
  if (shared::alivePeers() > 0) {
    QMessageBox::information(this, QStringLiteral("暂不能重载"),
        QStringLiteral("请先关闭其他使用同一目录的窗口，避免重载后登录身份或预约发生变化。"));
    return;
  }
  const auto version = shared::generation();
  const auto ret = QMessageBox::question(
      this, QStringLiteral("重新装载数据"),
      QStringLiteral("重新从数据文件装载会重置所有预约、提醒、评价、候诊队列和排班变更。\n"
                     "确定继续吗？"),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (ret != QMessageBox::Yes) return;

  // 先在单独的实例里校验，装载失败不能清掉正在使用的预约。
  static Hospital staged;
  if (!Loader::loadAll(staged, state().dataDir) || Loader::errorCount() || Loader::overflowCount()) {
    QMessageBox::critical(this, QStringLiteral("装载失败"),
                          QStringLiteral("数据装载失败，请检查数据目录：%1")
                              .arg(QString::fromLocal8Bit(state().dataDir)));
    notifier().error(QStringLiteral("数据装载失败"));
    return;
  }

  bool changed = false;
  {
    shared::Lock lock;
    changed = shared::alivePeers() > 0 || version != shared::generation();
    if (!changed) {
      db() = staged;
      shared::logOp(shared::OP_RELOAD, -1, -1, 0);
      shared::bump();
    }
  }
  if (changed) {
    QMessageBox::warning(this, QStringLiteral("已终止重载"),
        QStringLiteral("有新窗口连接或数据已更新，请重新核对。原记录已保留。"));
    return;
  }
  state().routeValid = false;
  state().jumpBooking = -1;
  updateStatusSummary();
  notifier().ok(QStringLiteral("数据已重新装载（未通过校验 %1 行，容量溢出 %2 处）")
                    .arg(Loader::errorCount())
                    .arg(Loader::overflowCount()));
  switchPage(currentPage());
}

void MainWindow::onRefreshCurrentPage() {
  const int page = currentPage();
  if (page >= 0 && page < pages_.size() && pages_[page] != nullptr) pages_[page]->refreshPage();
  notifier().info(QStringLiteral("已刷新「%1」")
                      .arg(QString::fromUtf8(pageTitle(page))));
}

void MainWindow::onNotice(int kind, const QString& msg) {
  QString tag;
  switch (kind) {
    case NOTICE_OK: tag = QStringLiteral("[成功]"); break;
    case NOTICE_WARN: tag = QStringLiteral("[提示]"); break;
    case NOTICE_ERROR: tag = QStringLiteral("[失败]"); break;
    default: tag = QStringLiteral("[信息]"); break;
  }
  const QString line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) +
                       QLatin1Char(' ') + tag + QLatin1Char(' ') + msg;
  if (log_) {
    log_->appendPlainText(line);
    log_->verticalScrollBar()->setValue(log_->verticalScrollBar()->maximum());
  }
  if (statusPage_) {
    statusPage_->setToolTip(msg);
    statusPage_->setText(QStringLiteral("当前：") +
                         QString::fromUtf8(pageTitle(currentPage())) + QStringLiteral("    ") +
                         msg);
  }
}

void MainWindow::onShowDemoClock() {
  if (!isAdmin() || !shared::demoClockAvailable()) return;
  QDialog dialog(this);
  dialog.setWindowTitle(QStringLiteral("演示时钟"));
  dialog.setObjectName(QStringLiteral("demoClockDialog"));
  dialog.setMinimumWidth(390);
  auto* layout = new QVBoxLayout(&dialog);
  auto* form = new QFormLayout;
  auto* date = new QDateEdit(clinicDate(ClinicCalendar::today()), &dialog);
  date->setObjectName(QStringLiteral("demoDateInput"));
  date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
  date->setDateRange(QDate(1970, 1, 1), QDate(9999, 12, 31));
  date->setCalendarPopup(true);
  date->setKeyboardTracking(false);
  date->setMinimumWidth(150);
  form->addRow(QStringLiteral("演示日期"), date);

  auto* period = new QComboBox(&dialog);
  period->setObjectName(QStringLiteral("demoPeriodInput"));
  period->addItems({slotText(0), slotText(1)});
  const int activePeriod = ClinicCalendar::demoPeriod();
  period->setCurrentIndex(activePeriod >= 0 ? activePeriod : (QTime::currentTime().hour() >= 12 ? 1 : 0));
  form->addRow(QStringLiteral("班次"), period);
  layout->addLayout(form);

  auto* shortcuts = new QHBoxLayout;
  const auto advance = [date, period](int direction) {
    const int next = period->currentIndex() + direction;
    const int changeDay = next < 0 ? -1 : next >= ClinicCalendar::kSlots ? 1 : 0;
    const QDate nextDate = date->date().addDays(changeDay);
    if (!nextDate.isValid() || nextDate < date->minimumDate() || nextDate > date->maximumDate()) return;
    date->setDate(nextDate);
    period->setCurrentIndex((next + ClinicCalendar::kSlots) % ClinicCalendar::kSlots);
  };
  auto* previous = new QPushButton(QStringLiteral("前一班"), &dialog);
  auto* next = new QPushButton(QStringLiteral("后一班"), &dialog);
  auto* today = new QPushButton(QStringLiteral("本机今天"), &dialog);
  shortcuts->addWidget(previous);
  shortcuts->addWidget(next);
  shortcuts->addWidget(today);
  connect(previous, &QPushButton::clicked, &dialog, [advance]() { advance(-1); });
  connect(next, &QPushButton::clicked, &dialog, [advance]() { advance(1); });
  connect(today, &QPushButton::clicked, &dialog, [date]() { date->setDate(clinicDate(ClinicCalendar::localDay())); });
  layout->addLayout(shortcuts);
  layout->addWidget(makeHint(QStringLiteral("应用后，连接此演示目录的三个端会一起切换。")));

  auto* buttons = new QDialogButtonBox(&dialog);
  auto* apply = buttons->addButton(QStringLiteral("应用到三端"), QDialogButtonBox::AcceptRole);
  apply->setObjectName(QStringLiteral("primary"));
  apply->setDefault(true);
  auto* reset = buttons->addButton(QStringLiteral("恢复本机时间"), QDialogButtonBox::ResetRole);
  buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  constexpr int kLocalTimeResult = 2;
  connect(reset, &QPushButton::clicked, &dialog, [&dialog]() { dialog.done(kLocalTimeResult); });
  const int result = dialog.exec();
  if (result == QDialog::Rejected) return;
  const int day = result == kLocalTimeResult ? 0
      : ClinicCalendar::kFirstDate + static_cast<int>(QDate(1970, 1, 1).daysTo(date->date()));
  if (!shared::setDemoTime(day, period->currentIndex())) {
    notifier().warn(QStringLiteral("无法调整当前演示的时钟。"));
    return;
  }
  updateStatusSummary();
  updateNotices();
  onRefreshCurrentPage();
}

void MainWindow::onShowAboutDialog() {
  QMessageBox::about(
      this, QStringLiteral("关于"),
      QStringLiteral("<b>医院门诊预约与智能导诊系统</b><br><br>"
                     "课程设计 —— 第 1 题<br>"
                     "图形界面：Qt %1（Qt Widgets）<br>"
                     "数据结构与业务算法：全部自行实现，见 src/<br><br>"
                     "六种数据结构：顺序表、环形队列、散列表、二维数组、带权图、带权二部图<br>"
                     "一个排序算法：插入排序")
          .arg(QString::fromLatin1(qVersion())));
}

// =============================================================================
//  状态栏摘要
// =============================================================================
void MainWindow::updateStatusSummary() {
  shared::Lock lock;
  if (demoClockLabel_) {
    const int period = ClinicCalendar::demoPeriod();
    demoClockLabel_->setText(period < 0
        ? QStringLiteral("演示模式 · 本机时间")
        : QStringLiteral("演示 · %1").arg(timeText(ClinicCalendar::today(), period)));
  }
  const Hospital& h = db();
  if (statusData_) {
    QString mode;
    if (shared::isOpen()) {
      const int peers = shared::alivePeers();
      if (peers > 0) {
        QStringList online;
        for (int i = 0; i < peers; ++i) {
          uint32_t pid = 0, role = 0;
          if (shared::peerInfo(i, &pid, &role))
            online.append(QString::fromUtf8(shared::roleText(role)));
        }
        online.removeDuplicates();
        mode = QStringLiteral("[共享 · %1 个对端 · %2] ").arg(peers).arg(online.join(QStringLiteral(" / ")));
      } else if (shared::hasStalePeer()) {
        mode = QStringLiteral("[共享 · 对端异常退出 · 写计数 %1] ")
                   .arg(shared::generation());
      } else {
        mode = QStringLiteral("[共享 · 暂无对端 · 写计数 %1] ").arg(shared::generation());
      }
    } else {
      mode = QStringLiteral("[单进程] ");
    }
    if (isAdmin())
      mode += QStringLiteral("科室 %1 · 医生 %2 · 患者 %3").arg(h.depts.size()).arg(h.doctors.size()).arg(h.patients.size());
    statusData_->setText(mode);
  }
}

namespace {
QString changeTitle(const BookingNotice& n) {
  if (n.newIndex == BookingNotice::awaitingChoice) return QStringLiteral("停诊待改约");
  if (n.newIndex < 0) return QStringLiteral("停诊取消");
  return n.oldIndex == n.newIndex ? QStringLiteral("医生换班") : QStringLiteral("停诊改约");
}

QString visitText(const Hospital& h, int index, int doctor) {
  const Booking& b = h.bookings[index];
  const Doctor& d = h.doctors[doctor];
  return QStringLiteral("%1    %2    %3 · %4    %5")
      .arg(QString::fromUtf8(b.ticket), timeText(b.day, b.slot), deptName(h, d.dept),
           doctorName(h, doctor), roomLabel(h, d.room));
}
}  // namespace

void MainWindow::updateNotices() {
  if (!noticeBtn_ || !state().loggedIn) return;
  const int patient = state().patient;
  int unread = 0;
  QString latest, called;
  calledBooking_ = -1;
  {
    shared::Lock lock;
    const Hospital& h = db();
    const VisitState& v = h.visits;
    const auto visit = nextVisit(h, patient);
    if (visit.waiting && visit.waiting->calledCount) {
      calledBooking_ = visit.booking;
      called = QStringLiteral("已叫到你  ·  %1 号  %2  →").arg(visit.waiting->queueNo)
          .arg(doctorName(h, visit.waiting->doctor));
    }
    for (int i = v.notices.size() - 1; i >= 0; --i) {
      const BookingNotice& n = v.notices.at(i);
      if (n.seq <= v.readThrough[patient]) break;
      if (h.bookings[n.oldIndex].patient != patient) continue;
      if (++unread == 1) {
        latest = changeTitle(n) + QStringLiteral("    ");
        if (n.newIndex == BookingNotice::awaitingChoice)
          latest += QStringLiteral("%1 请确认新的就诊安排").arg(QString::fromUtf8(h.bookings[n.oldIndex].ticket));
        else if (n.newIndex < 0)
          latest += QStringLiteral("%1 未能自动改约，请重新预约").arg(QString::fromUtf8(h.bookings[n.oldIndex].ticket));
        else
          latest += visitText(h, n.newIndex, n.toDoctor);
      }
    }
  }
  calledBtn_->setText(called);
  callAction_->setVisible(!called.isEmpty());
  if (noticeDialogCall_) {
    noticeDialogCall_->setText(called);
    noticeDialogCall_->setVisible(!called.isEmpty());
  }
  noticeBtn_->setText(unread ? QStringLiteral("预约提醒  (%1)").arg(unread) : QStringLiteral("预约提醒"));
  noticeBanner_->setText(QStringLiteral("%1 条未读    /    %2      查看详情  →").arg(unread).arg(latest));
  noticeBanner_->setVisible(unread > 0 && currentPage() != PAGE_HOME);
}

void MainWindow::openCalledVisit() {
  const int shown = calledBooking_;
  updateNotices();
  if (shown < 0 || shown != calledBooking_) return;
  state().jumpBooking = shown;
  switchPage(PAGE_QUEUE);
}

void MainWindow::showNotices() {
  const int patient = state().patient;
  struct Item {
    QString title, detail;
    int target, dept;
    bool unread, awaitingChoice;
  };
  QVector<Item> items;
  unsigned through = 0;
  {
    // 在锁内复制本人的通知快照，绝不拿着锁等用户关窗口。
    shared::Lock lock;
    const Hospital& h = db();
    const VisitState& v = h.visits;
    for (int i = v.notices.size() - 1; i >= 0; --i) {
      const BookingNotice& n = v.notices.at(i);
      const Booking& old = h.bookings[n.oldIndex];
      if (old.patient != patient) continue;
      if (items.isEmpty()) through = n.seq;
      const bool unread = n.seq > v.readThrough[patient];
      QString title = QStringLiteral("%1    %2    %3    %4")
          .arg(unread ? QStringLiteral("未读") : QStringLiteral("已读"), changeTitle(n),
               QString::fromUtf8(old.ticket), timeText(old.day, old.slot));
      QString detail = QStringLiteral("原预约    ") + visitText(h, n.oldIndex, n.fromDoctor);
      const bool awaiting = n.newIndex == BookingNotice::awaitingChoice;
      if (awaiting) {
        detail += QStringLiteral("\n\n原班次停诊，凭证已失效。请选择同一时间的其他同科医生，或原医生的其他时间。");
        if (n.wasWaiting) detail += QStringLiteral(" 原签到已撤销。");
      } else if (n.newIndex < 0) {
        detail += QStringLiteral("\n\n原凭证已取消，未能自动改约。请在原科室重新选择时段。");
      } else {
        detail += QStringLiteral("\n\n变更后    ") + visitText(h, n.newIndex, n.toDoctor);
        detail += n.newIndex == n.oldIndex ? QStringLiteral("\n\n就诊时间和凭证号不变，请留意接诊医生和诊室。")
                                           : QStringLiteral("\n\n原凭证已失效，请使用新凭证。");
        if (n.wasWaiting) detail += QStringLiteral(" 原签到已撤销，到院后请重新签到。");
        const Booking& next = h.bookings[n.newIndex];
        if (next.status != BOOKED || next.doctor != n.toDoctor)
          detail += QStringLiteral("\n该记录后来又有变化，当前状态请查看「我的预约」。");
      }
      items.append({title, detail, awaiting ? n.oldIndex : n.newIndex, h.doctors[n.fromDoctor].dept, unread, awaiting});
    }
  }
  QDialog dialog(this);
  dialog.setWindowTitle(QStringLiteral("预约提醒"));
  dialog.resize(710, 450);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(20, 18, 20, 18);
  layout->setSpacing(14);
  layout->addWidget(makePageTitle(QStringLiteral("预约提醒")));
  auto* called = new QPushButton(&dialog);
  called->setObjectName(QStringLiteral("noticeDialogCall"));
  called->setStyleSheet(QStringLiteral("QPushButton{background:#e0eee3;color:#214c39;font-weight:bold;text-align:left;}"));
  layout->addWidget(called);
  connect(called, &QPushButton::clicked, &dialog, [&]() {
    const int before = calledBooking_;
    updateNotices();
    if (before < 0 || before != calledBooking_) return;
    dialog.accept();
    openCalledVisit();
  });
  auto* list = new QListWidget(&dialog);
  list->setStyleSheet(QStringLiteral("QListWidget::item{padding:10px;}"));
  for (const auto& item : items) {
    auto* line = new QListWidgetItem(item.title, list);
    if (item.unread) line->setForeground(QColor("#865517"));
  }
  layout->addWidget(list, 1);
  list->setVisible(!items.isEmpty());
  auto* detail = new QLabel(QStringLiteral("暂无变更。医生停诊或换班时，相关的预约提醒会显示在这里。"), &dialog);
  detail->setTextFormat(Qt::PlainText);
  detail->setWordWrap(true);
  detail->setMinimumHeight(120);
  layout->addWidget(detail);
  auto* actions = new QHBoxLayout;
  auto* seen = new QPushButton(QStringLiteral("全部标为已读"), &dialog);
  seen->setEnabled(!items.isEmpty() && items.first().unread);
  auto* open = new QPushButton(&dialog);
  open->setObjectName(QStringLiteral("primary"));
  open->setVisible(!items.isEmpty());
  auto* closeBtn = new QPushButton(QStringLiteral("关闭"), &dialog);
  actions->addWidget(seen);
  actions->addStretch();
  actions->addWidget(closeBtn);
  actions->addWidget(open);
  layout->addLayout(actions);
  connect(list, &QListWidget::currentRowChanged, &dialog, [&](int row) {
    if (row < 0 || row >= items.size()) return;
    detail->setText(items[row].detail);
    const auto& item = items[row];
    open->setText(item.awaitingChoice ? QStringLiteral("选择改约方案") :
        item.target < 0 ? QStringLiteral("重新预约") : QStringLiteral("查看我的预约"));
  });
  connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
  connect(seen, &QPushButton::clicked, &dialog, [&]() {
    BookingOps::acknowledge(db(), patient, through);
    dialog.accept();
  });
  connect(open, &QPushButton::clicked, &dialog, [&]() {
    const int row = list->currentRow();
    if (row < 0) return;
    const Item& selected = items[row];
    dialog.accept();
    if (selected.target < 0) {
      state().jumpDept = selected.dept;
      switchPage(PAGE_BOOK);
    } else {
      state().jumpBooking = selected.target;
      switchPage(PAGE_MANAGE);
      if (selected.awaitingChoice) static_cast<ManagePage*>(pages_[PAGE_MANAGE])->openStoppedBooking(selected.target);
    }
  });
  if (!items.isEmpty()) list->setCurrentRow(0);
  noticeDialogCall_ = called;
  updateNotices();
  dialog.exec();
  noticeDialogCall_ = nullptr;
  if (currentPage() == PAGE_HOME) pages_[PAGE_HOME]->refreshPage();
  updateNotices();
}

}  // namespace qt
