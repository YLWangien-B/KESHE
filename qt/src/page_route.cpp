/* =============================================================================
 *  page_route.cpp  —  就诊路线页（含楼层平面图）
 * ========================================================================== */
#include "page_route.h"

#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QFrame>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

#include "floor_plan.h"
#include "load.h"
#include "qt_common.h"
#include "qt_role.h"
#include "service.h"

namespace qt {
namespace {
int roomSelection(const QComboBox* combo) {
  return combo->currentIndex() < 0 ? -1 : combo->currentData().toInt();
}
}


RoutePage::RoutePage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(20, 16, 20, 14);
  layout->setSpacing(12);
  auto* heading = new QHBoxLayout;
  heading->addWidget(makePageTitle(QStringLiteral("院内导航")));
  heading->addStretch();
  if (isPatient()) {
    auto* import = new QPushButton(QStringLiteral("导入预约诊室"), this);
    heading->addWidget(import);
    connect(import, &QPushButton::clicked, this, &RoutePage::onImportDestination);
  }
  layout->addLayout(heading);

  auto* row = new QHBoxLayout;
  row->addWidget(new QLabel(QStringLiteral("起点"), this));
  fromCombo_ = new QComboBox(this);
  toCombo_ = new QComboBox(this);
  for (auto* combo : {fromCombo_, toCombo_}) {
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(11);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
  row->addWidget(fromCombo_, 1);
  auto* swapBtn = new QPushButton(QStringLiteral("交换起终点"), this);
  row->addWidget(swapBtn);
  row->addWidget(new QLabel(QStringLiteral("终点"), this));
  row->addWidget(toCombo_, 1);
  auto* queryBtn = new QPushButton(QStringLiteral("查询路线"), this);
  queryBtn->setObjectName(QStringLiteral("primary"));
  row->addWidget(queryBtn);
  layout->addLayout(row);

  auto* options = new QHBoxLayout;
  liftOnly_ = new QCheckBox(QStringLiteral("跨层只乘电梯"), this);
  liftOnly_->setObjectName(QStringLiteral("liftOnly"));
  options->addWidget(liftOnly_);
  options->addStretch();
  showCodeCheck_ = new QCheckBox(QStringLiteral("房间号优先"), this);
  showCodeCheck_->setChecked(true);
  options->addWidget(showCodeCheck_);
  layout->addLayout(options);

  auto* splitter = new QSplitter(Qt::Horizontal, this);
  auto* instructions = new QFrame(splitter);
  instructions->setObjectName(QStringLiteral("routeInstructions"));
  instructions->setStyleSheet(QStringLiteral(
      "#routeInstructions{background:white;border:1px solid #d9e2da;border-radius:5px;}"
      "#routeSteps{border:0;} #routeSteps::item{padding:8px;border-bottom:1px solid #e5ebe5;}"
      "#routeSteps::item:selected{background:#e1eee6;color:#214c39;border-left:3px solid #285d48;}"));
  instructions->setMinimumWidth(250);
  auto* guide = new QVBoxLayout(instructions);
  guide->setContentsMargins(14, 13, 14, 12);
  summary_ = new QLabel(instructions);
  summary_->setWordWrap(true);
  summary_->setStyleSheet(QStringLiteral("font-size:17px;font-weight:bold;color:#254a3a;"));
  guide->addWidget(summary_);
  steps_ = new QListWidget(instructions);
  steps_->setObjectName(QStringLiteral("routeSteps"));
  steps_->setWordWrap(true);
  steps_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  guide->addWidget(steps_, 1);

  auto* map = new QWidget(splitter);
  auto* mapLayout = new QVBoxLayout(map);
  mapLayout->setContentsMargins(0, 0, 0, 0);
  auto* playbackBar = new QHBoxLayout;
  play_ = new QPushButton(QStringLiteral("播放路线"), this);
  play_->setObjectName(QStringLiteral("routePlay"));
  play_->setEnabled(false);
  playbackHint_ = makeHint(QString());
  playbackHint_->setObjectName(QStringLiteral("routePlaybackStatus"));
  playbackBar->addWidget(play_);
  playbackBar->addWidget(playbackHint_, 1);
  mapLayout->addLayout(playbackBar);

  plan_ = new FloorPlanView(map);
  plan_->setMinimumHeight(270);
  mapLayout->addWidget(plan_, 1);
  auto* key = makeHint(QStringLiteral(
      "<b style='color:#166e62'>━━ 步行</b>　 <b style='color:#7658a0'>┅┅ 换层</b>　 ● 播放位置"
      "　　　 点房间设起点 · Shift 点击设终点 · Ctrl 滚轮缩放"));
  mapLayout->addWidget(key);
  splitter->addWidget(instructions);
  splitter->addWidget(map);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 1);
  splitter->setSizes({262, 800});
  layout->addWidget(splitter, 1);

  connect(liftOnly_, &QCheckBox::toggled, this, [this]() {
    if (fromCombo_->count() && toCombo_->count()) applyRouteQuery();
  });
  connect(play_, &QPushButton::clicked, plan_, &FloorPlanView::togglePlayback);
  connect(steps_, &QListWidget::currentRowChanged, plan_, &FloorPlanView::seekStep);
  connect(plan_, &FloorPlanView::playbackChanged, this, [this](int step, bool playing, bool end) {
    play_->setEnabled(plan_->hasPlayback());
    play_->setText(playing ? QStringLiteral("暂停") : end ? QStringLiteral("重播路线")
                                                          : plan_->isPaused() ? QStringLiteral("继续播放") : QStringLiteral("播放路线"));
    playbackHint_->setText(step >= 0 && step < directions_.size()
        ? directions_[step] : QStringLiteral("查询后可播放路线，或选择左侧某一步。"));
    QSignalBlocker block(steps_);
    steps_->setCurrentRow(step);
  });

  connect(queryBtn, &QPushButton::clicked, this, &RoutePage::onQuery);
  connect(swapBtn, &QPushButton::clicked, this, &RoutePage::onSwap);
  connect(fromCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &RoutePage::onFromChanged);
  connect(toCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &RoutePage::onToChanged);
  connect(plan_, &FloorPlanView::roomClicked, this, &RoutePage::onRoomClicked);
  connect(showCodeCheck_, &QCheckBox::toggled, this, &RoutePage::onShowCodeToggled);
}

void RoutePage::refreshPage() {
  QtState& st = state();

  fillRoomCombos();

  // 恢复状态里的起终点
  // 下拉框按楼层分组排列，所以「第几项」!= 「房间在 h.rooms 里的下标」。
  // 一律通过 itemData 换算，别用 currentIndex()。
  auto setComboByRoom = [](QComboBox* c, int room) {
    for (int k = 0; k < c->count(); ++k)
      if (c->itemData(k).toInt() == room) {
        c->setCurrentIndex(k);
        return;
      }
    if (c->count() > 0) c->setCurrentIndex(0);
  };

  syncing_ = true;
  setComboByRoom(fromCombo_, st.routeFrom);
  setComboByRoom(toCombo_, st.routeTo);
  if (st.routeTo < 0) toCombo_->setCurrentIndex(-1);
  syncing_ = false;

  st.routeFrom = roomSelection(fromCombo_);
  st.routeTo = roomSelection(toCombo_);

  if (st.jumpToRoom) {
    st.jumpToRoom = false;
    applyRouteQuery();
    return;
  }
  fillRouteTable();
  syncPlanToState();
}

// 起终点下拉框：按楼层分组列出全部房间
void RoutePage::fillRoomCombos() {
  Hospital& h = db();
  const int keepFrom = roomSelection(fromCombo_);
  const int keepTo = state().routeTo;

  QSignalBlocker b1(fromCombo_);
  QSignalBlocker b2(toCombo_);
  fromCombo_->clear();
  toCombo_->clear();
  for (int floor = 0; floor < kMaxFloor; ++floor) {
    for (int i = 0; i < h.rooms.size(); ++i) {
      if (h.rooms[i].floor != floor) continue;
        const auto& r = h.rooms[i];
      const auto code = QString::fromUtf8(r.code);
      const auto floorName = floorText(r.floor);
      const auto name = QString::fromUtf8(r.name);
      const auto text = QStringLiteral("%1 · %2").arg(code, name.startsWith(floorName)
          ? name : floorName + QLatin1Char(' ') + name);
      fromCombo_->addItem(text, i);
      toCombo_->addItem(text, i);
    }
  }

  auto restore = [](QComboBox* c, int want) {
    if (c->count() == 0) return;
    int target = 0;
    for (int k = 0; k < c->count(); ++k)
      if (c->itemData(k).toInt() == want) target = k;
    c->setCurrentIndex(want < 0 ? -1 : target);
  };
  restore(fromCombo_, keepFrom);
  restore(toCombo_, keepTo);
}

void RoutePage::onFromChanged(int) {
  if (syncing_) return;
  state().routeFrom = roomSelection(fromCombo_);
  state().routeValid = false;  // 起终点变了，旧结果作废
  fillRouteTable();
  syncPlanToState();
}

void RoutePage::onToChanged(int) {
  if (syncing_) return;
  state().routeTo = roomSelection(toCombo_);
  state().routeValid = false;
  fillRouteTable();
  syncPlanToState();
}

void RoutePage::onSwap() {
  QtState& st = state();
  if (fromCombo_->currentIndex() < 0 || toCombo_->currentIndex() < 0) return;
  const QSignalBlocker a(fromCombo_), b(toCombo_);
  const int previousStart = fromCombo_->currentIndex();
  fromCombo_->setCurrentIndex(toCombo_->currentIndex());
  toCombo_->setCurrentIndex(previousStart);
  st.routeFrom = roomSelection(fromCombo_);
  st.routeTo = roomSelection(toCombo_);
  applyRouteQuery();
}

// 一键导入就诊目的地：列出当前患者「已预约」的记录，选中后把该医生诊室设为终点
void RoutePage::onImportDestination() {
  Hospital& h = db();
  const int patient = state().patient;
  if (patient < 0 || patient >= h.patients.size()) {
    notifier().warn(QStringLiteral("请先登录"));
    return;
  }

  QVector<int> cand;
  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.patient != patient) continue;
    if (b.status != BOOKED) continue;  // 只看还没就诊的
    if (b.doctor < 0 || b.doctor >= h.doctors.size()) continue;
    if (h.doctors[b.doctor].room < 0) continue;  // 该医生没安排诊室，导不了
    cand.append(i);
  }
  if (cand.isEmpty()) {
    notifier().warn(QStringLiteral("你还没有「已预约」的记录（或预约的医生未安排诊室）"));
    return;
  }

  int pick = cand.first();
  if (cand.size() > 1) {
    QStringList items;
    for (int idx : cand) {
      const Booking& b = h.bookings[idx];
      const Doctor& d = h.doctors[b.doctor];
      items << QStringLiteral("%1 · %2 %3 · %4%5")
                   .arg(QString::fromUtf8(b.ticket), deptName(h, d.dept),
                        QString::fromUtf8(d.name), dayText(b.day), slotText(b.slot));
    }
    bool ok = false;
    const QString chosen = QInputDialog::getItem(
        this, QStringLiteral("导入目的地"),
        QStringLiteral("选一条预约，把它的诊室设为终点："), items, 0, false, &ok);
    if (!ok) return;
    const int pos = items.indexOf(chosen);
    if (pos < 0) return;
    pick = cand[pos];
  }

  if (pick >= h.bookings.size() || h.bookings[pick].status != BOOKED ||
      h.bookings[pick].patient != patient) {
    notifier().warn(QStringLiteral("此预约已变化，请重新选择目的地。"));
    return;
  }
  const Booking& b = h.bookings[pick];
  const Doctor& d = h.doctors[b.doctor];
  const int room = d.room;
  if (room < 0 || room >= h.rooms.size()) {
    notifier().warn(QStringLiteral("该预约尚未分配诊室。"));
    return;
  }

  state().routeTo = room;
  state().routeValid = false;
  // 下拉框按楼层分组，要用 itemData 找回位置，不能拿房间下标当下拉位置
  for (int k = 0; k < toCombo_->count(); ++k) {
    if (toCombo_->itemData(k).toInt() == room) {
      toCombo_->setCurrentIndex(k);
      break;
    }
  }
  applyRouteQuery();  // 立刻把路线算出来并画在图上
  if (state().routeValid && state().route.found) notifier().ok(QStringLiteral("已把 %1 医生的诊室（%2）设为目的地")
                    .arg(QString::fromUtf8(d.name), roomName(h, room)));
}

void RoutePage::onQuery() { applyRouteQuery(); }

void RoutePage::applyRouteQuery() {
  Hospital& h = db();
  QtState& st = state();
  st.routeFrom = roomSelection(fromCombo_);
  st.routeTo = roomSelection(toCombo_);

  if (st.routeFrom == st.routeTo || st.routeFrom < 0 || st.routeTo < 0 ||
      !fromCombo_->count() || !toCombo_->count()) {
    st.routeValid = false;
    fillRouteTable();
    if (st.routeFrom >= 0 && st.routeFrom == st.routeTo)
      summary_->setText(QStringLiteral("起终点相同，已在目的地"));
    syncPlanToState();
    return;
  }
  if (liftOnly_->isChecked()) {
    static WeightedGraph lift;
    if (!Loader::loadLiftRoad(h, st.dataDir, lift)) {
      st.routeValid = false;
      fillRouteTable();
      syncPlanToState();
      summary_->setText(QStringLiteral("当前楼层数据与路网不一致，无法核对电梯路线。"));
      return;
    }
    st.route = Route::via(h, lift, st.routeFrom, st.routeTo);
  } else {
    st.route = Route::between(h, st.routeFrom, st.routeTo);
  }
  st.routeValid = true;
  if (!st.route.found) {
    notifier().error(QStringLiteral("两点之间不连通（路网里没有把它们连起来的通道）"));
    fillRouteTable();
    syncPlanToState();
    return;
  }

  notifier().ok(QStringLiteral("路线查询：%1 → %2，全程 %3 米，途经 %4 个节点，换层 %5 次")
                    .arg(QString::fromUtf8(h.rooms[st.routeFrom].code),
                         QString::fromUtf8(h.rooms[st.routeTo].code))
                    .arg(st.route.totalDistance)
                    .arg(st.route.stepCount)
                    .arg(st.route.floorChanges));
  fillRouteTable();
  syncPlanToState();
}

void RoutePage::fillRouteTable() {
  Hospital& h = db();
  QtState& st = state();

  QSignalBlocker block(steps_);
  steps_->clear();
  directions_.clear();
  if (!st.routeValid) {
    summary_->setText(QStringLiteral("路线步骤"));
    auto* item = new QListWidgetItem(QStringLiteral("选择起点和终点后查询路线。"), steps_);
    item->setFlags(Qt::NoItemFlags);
    return;
  }
  if (!st.route.found) {
    summary_->setText(liftOnly_->isChecked() ? QStringLiteral("没有可用的电梯路线")
                                             : QStringLiteral("起终点之间没有路线"));
    return;
  }

  summary_->setText(QStringLiteral("%1 米  ·  %2").arg(st.route.totalDistance)
      .arg(st.route.floorChanges ? QStringLiteral("换层 %1 次").arg(st.route.floorChanges) : QStringLiteral("同层通行")));
  for (int i = 0; i < st.route.stepCount; ++i) {
    const Room& room = h.rooms[st.route.steps[i]];
    const auto code = QString::fromUtf8(room.code);
    const auto name = QString::fromUtf8(room.name);
    QString action;
    const bool end = i + 1 == st.route.stepCount;
    if (i + 1 < st.route.stepCount) {
      const auto& next = h.rooms[st.route.steps[i + 1]];
      action = QStringLiteral("沿走廊前往 %1").arg(QString::fromUtf8(next.code));
      if (room.floor != next.floor) {
        const auto byLift = name.contains(QStringLiteral("电梯"));
        action = QStringLiteral("%1 · 前往 %2")
                     .arg(byLift ? QStringLiteral("乘电梯") : QStringLiteral("走楼梯"), floorText(next.floor));
      }
    } else {
      action = QStringLiteral("已到达 %1").arg(name);
    }
    directions_ << action;
    const auto prefix = i == 0 ? QStringLiteral("起点") : i + 1 == st.route.stepCount ? QStringLiteral("终点")
                                     : QString::number(i + 1).rightJustified(2, QLatin1Char('0'));
    const QString step = end ? QStringLiteral("抵达目的地") : action;
    auto* line = new QListWidgetItem(QStringLiteral("%1   %2\n%3\n%4 · %5 米")
        .arg(prefix, code, name, step).arg(st.route.cumulative[i]), steps_);
    line->setToolTip(QStringLiteral("%1 · %2").arg(name, floorText(room.floor)));
  }
}

void RoutePage::syncPlanToState() {
  QtState& st = state();
  st.floorShowCode = showCodeCheck_->isChecked();
  plan_->setShowCode(st.floorShowCode);
  plan_->rebuild();
}

void RoutePage::onRoomClicked(int roomIndex, bool shift) {
  Hospital& h = db();
  QtState& st = state();
  if (roomIndex < 0 || roomIndex >= h.rooms.size()) return;

  syncing_ = true;
  if (shift) {
    st.routeTo = roomIndex;
    for (int k = 0; k < toCombo_->count(); ++k)
      if (toCombo_->itemData(k).toInt() == roomIndex) toCombo_->setCurrentIndex(k);
    notifier().info(QStringLiteral("终点已设为 %1（%2）").arg(QString::fromUtf8(h.rooms[roomIndex].code),
                                                             QString::fromUtf8(h.rooms[roomIndex].name)));
  } else {
    st.routeFrom = roomIndex;
    for (int k = 0; k < fromCombo_->count(); ++k)
      if (fromCombo_->itemData(k).toInt() == roomIndex) fromCombo_->setCurrentIndex(k);
    notifier().info(QStringLiteral("起点已设为 %1（%2）").arg(QString::fromUtf8(h.rooms[roomIndex].code),
                                                             QString::fromUtf8(h.rooms[roomIndex].name)));
  }
  st.routeValid = false;  // 起终点变了，旧结果作废
  syncing_ = false;

  fillRouteTable();
  syncPlanToState();
}

void RoutePage::onShowCodeToggled(bool on) {
  state().floorShowCode = on;
  syncPlanToState();
}

}  // namespace qt
