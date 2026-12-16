/* =============================================================================
 *  page_triage.cpp  —  智能导诊页
 * ========================================================================== */
#include "page_triage.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "service_extra.h"

namespace qt {

namespace {
constexpr int kMaxPick = kMaxPickedSymptom;  // 一次最多选几个症状（与 service.h 的 kMaxPickedSymptom 一致）
}

TriagePage::TriagePage(QWidget* parent) : PageBase(parent) {
  auto* root = new QVBoxLayout(this);

  root->addWidget(makePageTitle(QStringLiteral("智能导诊")));
  root->addWidget(makeHint(QStringLiteral("勾选至多 8 种症状，查看匹配科室和推荐理由。结果用于演示挂号流程，不能用于诊断。")));

  auto* body = new QHBoxLayout();

  // ---------------- 左：选症状 ----------------
  auto* leftBox = new QGroupBox(QStringLiteral("选择症状（最多 %1 个）").arg(kMaxPick), this);
  auto* leftLayout = new QVBoxLayout(leftBox);

  auto* quick = new QHBoxLayout;
  keywords_ = new QLineEdit(leftBox);
  keywords_->setObjectName(QStringLiteral("symptomKeywords"));
  keywords_->setPlaceholderText(QStringLiteral("如 发热 咳嗽"));
  keywords_->setClearButtonEnabled(true);
  keywords_->setMaxLength(100);
  connect(keywords_, &QLineEdit::textChanged, this, [this](const QString& text) {
    if (!text.isEmpty() || !pickedLabel_) return;
    int count = 0;
    for (auto* box : symptomBoxes_) if (box->isChecked()) ++count;
    pickedLabel_->setText(QStringLiteral("已选 %1 个症状（最多 %2 个）").arg(count).arg(kMaxPick));
  });
  auto* match = new QPushButton(QStringLiteral("勾选"), leftBox);
  quick->addWidget(keywords_, 1);
  quick->addWidget(match);
  leftLayout->addLayout(quick);
  connect(match, &QPushButton::clicked, this, &TriagePage::matchKeywords);
  connect(keywords_, &QLineEdit::returnPressed, this, &TriagePage::matchKeywords);

  auto* scroll = new QScrollArea(leftBox);
  scroll->setWidgetResizable(true);
  symptomBody_ = new QWidget(scroll);
  symptomGrid_ = new QGridLayout(symptomBody_);
  symptomGrid_->setSpacing(6);
  scroll->setWidget(symptomBody_);
  leftLayout->addWidget(scroll, 1);

  pickedLabel_ = makeHint(QStringLiteral("已选 0 个症状"));
  leftLayout->addWidget(pickedLabel_);

  auto* btnRow = new QHBoxLayout();
  auto* runBtn = new QPushButton(QStringLiteral("开始导诊"), leftBox);
  runBtn->setDefault(true);
  runBtn->setObjectName(QStringLiteral("primary"));
  auto* clearBtn = new QPushButton(QStringLiteral("清空"), leftBox);
  btnRow->addWidget(runBtn);
  btnRow->addWidget(clearBtn);
  leftLayout->addLayout(btnRow);

  body->addWidget(leftBox, 0);

  // ---------------- 右：推荐结果 ----------------
  auto* rightBox = new QGroupBox(QStringLiteral("推荐科室（按匹配得分排序）"), this);
  auto* rightLayout = new QVBoxLayout(rightBox);

  resultTable_ = new QTableWidget(rightBox);
  setupReadOnlyTable(resultTable_, 0, 6,
                     {QStringLiteral("名次"), QStringLiteral("科室"), QStringLiteral("得分"),
                      QStringLiteral("命中症状"), QStringLiteral("位置"),
                      QStringLiteral("医生推荐（最多三位）")},
                     false);  // 最后一列不拉伸：6 列固定宽度加起来会超出可用宽度
  // 前五列按内容给固定宽度；最后一列吃掉剩余空间并允许换行显示多位医生
  resultTable_->setColumnWidth(0, 52);
  resultTable_->setColumnWidth(1, 120);
  resultTable_->setColumnWidth(2, 56);
  resultTable_->setColumnWidth(3, 190);
  resultTable_->setColumnWidth(4, 130);
  resultTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
  rightLayout->addWidget(resultTable_, 1);

  // 「去预约该科室」：导诊完直接跳到预约页，并把这个科室筛出来。
  // 旧 ImGui 版每行有个「去预约」小按钮，迁到 Qt 时漏掉了，这里补回来。
  // 除了按钮，双击结果行也能跳 —— 双保险，不用先想清楚该点哪儿。
  goBookingBtn_ = new QPushButton(QStringLiteral("去预约该科室"), rightBox);
  goBookingBtn_->setToolTip(
      QStringLiteral("跳到「在线预约」并筛出该科室的医生（也可以直接双击结果行）"));
  goBookingBtn_->setEnabled(false);
  rightLayout->addWidget(goBookingBtn_);

  detailLabel_ = makeHint(QStringLiteral(
      "选中一个科室后，这里会列出它的全部出诊医生 —— 导诊只到「科室」这一层，"
      "选哪位医生是下一步的事。"));
  detailLabel_->setMinimumHeight(60);
  rightLayout->addWidget(detailLabel_);

  body->addWidget(rightBox, 1);
  root->addLayout(body, 1);

  connect(runBtn, &QPushButton::clicked, this, &TriagePage::onRunTriage);
  connect(clearBtn, &QPushButton::clicked, this, &TriagePage::onClearPicked);
  connect(resultTable_, &QTableWidget::currentCellChanged, this, &TriagePage::onResultClicked);
  connect(goBookingBtn_, &QPushButton::clicked, this, &TriagePage::onGoBooking);
  // 双击结果行 = 选中 + 直接跳过去
  connect(resultTable_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
    onResultClicked(row, 0);
    onGoBooking();
  });

  buildSymptomChecks();
}

// 症状复选框：从二部图的症状侧顶点表生成（症状名就是顶点名）
//
// 这个函数会被反复调用（每次切到本页 refreshPage 都会走一遍）。
// 所以必须做到「数量没变就直接返回」——否则每切一次页就重建 25 个复选框，
// 白白消耗控件对象；而且旧控件如果只 deleteLater 而没有转一圈事件循环，
// 它们仍然挂在父控件下，findChildren 会数出 25、50、75、100 这样的累积值。
void TriagePage::buildSymptomChecks() {
  Hospital& h = db();
  if (!symptomBody_ || !symptomGrid_) return;

  // 数量没变就不用重建（症状是所有数据里最稳定的一类，基本不会变）
  const int want = h.symptomGraph.symptomCount();
  if (symptomBoxes_.size() == want && want > 0) return;

  // 数量变了才重建。这里用 delete 而不是 deleteLater：
  // 立刻销毁，父控件下的子控件数量马上就是对的，不会留下「半删除」的中间态。
  symptomBoxes_.clear();
  while (QLayoutItem* item = symptomGrid_->takeAt(0)) {
    if (QWidget* w = item->widget()) {
      w->hide();
      delete w;
    }
    delete item;
  }

  const int cols = 3;  // 每行三个
  for (int i = 0; i < h.symptomGraph.symptomCount(); ++i) {
    auto* cb = new QCheckBox(QString::fromUtf8(h.symptomGraph.symptomName(i)), symptomBody_);
    symptomBoxes_.append(cb);
    symptomGrid_->addWidget(cb, i / cols, i % cols);
    connect(cb, &QCheckBox::checkStateChanged, this, [this](int) {
      int n = 0;
      for (QCheckBox* b : symptomBoxes_)
        if (b->isChecked()) ++n;
      for (QCheckBox* b : symptomBoxes_) b->setEnabled(n < kMaxPick || b->isChecked());
      selectedDept_ = -1;
      goBookingBtn_->setEnabled(false);
      lastResult_ = TriageResult();
      resultTable_->setRowCount(0);
      detailLabel_->setText(QStringLiteral("点击「开始导诊」更新推荐结果。"));
      pickedLabel_->setText(QStringLiteral("已选 %1 个症状（最多 %2 个）").arg(n).arg(kMaxPick));
    });
  }
  symptomGrid_->setRowStretch((h.symptomGraph.symptomCount() + cols - 1) / cols, 1);
}

void TriagePage::refreshPage() {
  buildSymptomChecks();
  // 共享区刷新不清空患者正在填写的症状。
  if (lastResult_.count && keywords_->text().isEmpty()) {
    const int row = resultTable_->currentRow();
    onRunTriage();
    if (row > 0 && row < lastResult_.count) { resultTable_->selectRow(row); onResultClicked(row, 0); }
  }
}

// 只匹配词表中的完整名称。保留手动勾选，未识别的词留在输入框中便于修正。
void TriagePage::matchKeywords() {
  const auto tokens = keywords_->text().split(QRegularExpression(QStringLiteral("[\\s,，、;；]+")), Qt::SkipEmptyParts);
  if (tokens.isEmpty()) { keywords_->setFocus(); return; }
  QStringList missing;
  int n = 0;
  for (const auto& word : tokens) {
    bool matched = false;
    for (auto* box : symptomBoxes_) {
      if (box->text() != word) continue;
      if (!box->isEnabled()) break;
      if (!box->isChecked()) { box->setChecked(true); ++n; }
      matched = true;
      break;
    }
    if (!matched && !missing.contains(word)) missing << word;
  }
  keywords_->setText(missing.join(QLatin1Char(' ')));
  if (!missing.isEmpty()) {
    pickedLabel_->setText(QStringLiteral("框内 %1 个词未勾选，请检查名称或 8 项上限。").arg(missing.size()));
    keywords_->setFocus();
  } else if (n == 0) {
    pickedLabel_->setText(QStringLiteral("这些症状已选中，请核对后开始导诊。"));
  }
}

void TriagePage::onClearPicked() {
  keywords_->clear();
  selectedDept_ = -1;
  goBookingBtn_->setEnabled(false);
  for (QCheckBox* cb : symptomBoxes_) cb->setChecked(false);
  resultTable_->setRowCount(0);
  lastResult_ = TriageResult();
  pickedLabel_->setText(QStringLiteral("已选 0 个症状（最多 %1 个）").arg(kMaxPick));
  detailLabel_->setText(QStringLiteral(
      "选中症状后点「开始导诊」。得分 = 所选症状与该科室的关联强度之和；"
      "得分相同的科室按先来后到排，保证同样的输入得到同样的推荐。"));
}

void TriagePage::onRunTriage() {
  Hospital& h = db();

  if (!keywords_->text().trimmed().isEmpty()) {
    matchKeywords();
    if (!keywords_->text().trimmed().isEmpty()) return;
  }
  // 收集选中的症状顶点号
  int picked[BipartiteGraph::kMaxSymptoms];
  int n = 0;
  for (int i = 0; i < symptomBoxes_.size() && n < kMaxPick; ++i)
    if (symptomBoxes_[i]->isChecked()) picked[n++] = i;

  if (n == 0) {
    notifier().warn(QStringLiteral("请先至少选择一个症状"));
    return;
  }

  pickedLabel_->setText(QStringLiteral("已选 %1 个症状（最多 %2 个）").arg(n).arg(kMaxPick));
  lastResult_ = Triage::run(h, picked, n);

  // 命中的症状名列表，拼成一句话
  auto matchedText = [&h](const TriageItem& it) {
    QStringList names;
    for (int k = 0; k < it.matchCount; ++k)
      names << QString::fromUtf8(h.symptomGraph.symptomName(it.matched[k]));
    return names.join(QStringLiteral("、"));
  };

  resultTable_->setRowCount(lastResult_.count);
  for (int r = 0; r < lastResult_.count; ++r) {
    const TriageItem& it = lastResult_.items[r];
    // 该科室的医生：按「患者评分 50% + 职称 30%」排序（扩展要求第 3 条：
    // 科室预约推荐时参考评分）。这里还没选定时段，所以不含「余号」这一项。
    int ranked[8];
    const int rankedCount = DoctorRank::rankQuality(h, it.dept, ranked, 8);
    QStringList docNames;
    for (int k = 0; k < rankedCount && k < 3; ++k) {
      docNames << QString::fromUtf8(h.doctors[ranked[k]].name);
    }

    if (docNames.isEmpty()) docNames << QStringLiteral("（暂无出诊医生）");
    const QStringList cells = {
        QString::number(r + 1),
        deptName(h, it.dept),
        QString::number(it.score),
        matchedText(it),
        QString::fromUtf8(h.depts[it.dept].location),
        docNames.join(QStringLiteral("、")),
    };
    for (int c = 0; c < cells.size(); ++c) {
      auto* item = new QTableWidgetItem(cells[c]);
      if (c == 0 || c == 2) item->setTextAlignment(Qt::AlignCenter);
      if (c == 1) {
        // 名次列用科室色做标记，和平面图的配色对应
        const QColor dc = deptColor(it.dept);
        item->setForeground(dc.lighter(150));
      }
      item->setToolTip(cells[c]);
      resultTable_->setItem(r, c, item);
    }
  }
  resultTable_->resizeRowsToContents();

  if (lastResult_.count == 0) {
    notifier().warn(QStringLiteral("所选症状没有匹配到任何科室"));
  } else {
    notifier().ok(QStringLiteral("导诊完成：推荐 %1 个科室，第一名是 %2（得分 %3）")
                      .arg(lastResult_.count)
                      .arg(deptName(h, lastResult_.items[0].dept))
                      .arg(lastResult_.items[0].score));
    onResultClicked(0, 0);
    resultTable_->selectRow(0);
  }
}

// 点某一行 -> 下方显示这个科室的完整医生列表
void TriagePage::onResultClicked(int row, int) {
  Hospital& h = db();
  if (row < 0 || row >= lastResult_.count) return;
  const TriageItem& it = lastResult_.items[row];
  selectedDept_ = it.dept;
  goBookingBtn_->setEnabled(true);

  QStringList lines;
  Hospital& hh = db();
  for (int i = 0; i < hh.doctors.size(); ++i) {
    if (hh.doctors[i].dept != it.dept) continue;
    const Doctor& d = hh.doctors[i];
    QString rank = QStringLiteral("暂无评价");
    if (d.rankCount > 0)
      rank = QStringLiteral("%1 分").arg(
          QString::number(static_cast<double>(d.rankSum) / d.rankCount, 'f', 1));
    lines << QStringLiteral("%1 %2（%3）— %4，评分 %5")
                 .arg(QString::fromUtf8(d.code), QString::fromUtf8(d.name),
                      QString::fromUtf8(d.title), QString::fromUtf8(d.skill), rank);
  }
  BookingOps::Choice first{};
  const bool available = !h.bookings.full() && BookingOps::choices(h, state().patient, it.dept, &first, 1);
  const QString next = available ? QStringLiteral("最早可约 %1 · %2").arg(timeText(first.day, first.slot), doctorName(h, first.doctor))
                                 : QStringLiteral("本周暂无适合你的号源，可在预约页查看其他科室");
  goBookingBtn_->setText(available ? QStringLiteral("去预约该科室") : QStringLiteral("查看科室排班"));
  detailLabel_->setTextFormat(Qt::PlainText);
  detailLabel_->setText(QStringLiteral("%1    /    %2    /    共 %3 名医生\n%4")
      .arg(deptName(h, it.dept), next).arg(lines.size()).arg(lines.mid(0, 3).join(QLatin1Char('\n'))));
  detailLabel_->setToolTip(lines.join(QLatin1Char('\n')));
}

// 跳到在线预约，预选该科室
void TriagePage::onGoBooking() {
  if (selectedDept_ < 0) {
    notifier().warn(QStringLiteral("请先在结果表里选中一个科室"));
    return;
  }
  Hospital& h = db();
  state().jumpDept = selectedDept_;
  notifier().info(QStringLiteral("已跳到「在线预约」，并筛出「%1」的医生")
                      .arg(deptName(h, selectedDept_)));
  if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
}

}  // namespace qt
