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
#include <QPlainTextEdit>
#include <QShortcut>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "service_extra.h"
#include "symptom_text.h"

namespace qt {

namespace {
constexpr int kMaxDescription = 240;
constexpr int kMaxPick = kMaxPickedSymptom;  // 一次最多选几个症状（与 service.h 的 kMaxPickedSymptom 一致）
}

TriagePage::TriagePage(QWidget* parent) : PageBase(parent) {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(20, 16, 20, 14);
  root->setSpacing(10);
  root->addWidget(makePageTitle(QStringLiteral("智能导诊")));
  root->addWidget(makeHint(QStringLiteral("核对症状后查看推荐科室。结果仅供挂号参考。")));

  auto* body = new QHBoxLayout();

  // ---------------- 左：选症状 ----------------
  auto* leftBox = new QGroupBox(QStringLiteral("你的症状"), this);
  leftBox->setMinimumWidth(365);
  auto* leftLayout = new QVBoxLayout(leftBox);
  leftLayout->addWidget(makeHint(QStringLiteral("描述哪里不舒服，也可直接在下面勾选。")));
  keywords_ = new QPlainTextEdit(leftBox);
  keywords_->setObjectName(QStringLiteral("symptomKeywords"));
  keywords_->setPlaceholderText(QStringLiteral("如 头疼，嗓子也疼"));
  keywords_->setFixedHeight(62);
  keywords_->setTabChangesFocus(true);
  leftLayout->addWidget(keywords_);
  auto* quick = new QHBoxLayout;
  auto* match = new QPushButton(QStringLiteral("提取症状"), leftBox);
  quick->addStretch();
  quick->addWidget(match);
  leftLayout->addLayout(quick);
  extraction_ = makeHint(QString());
  extraction_->setObjectName(QStringLiteral("extractionSummary"));
  extraction_->setTextFormat(Qt::PlainText);
  extraction_->hide();
  leftLayout->addWidget(extraction_);
  leftLayout->addWidget(makeHint(QStringLiteral("核对下方勾选，最多保留 8 项。")));
  connect(keywords_, &QPlainTextEdit::textChanged, this, [this]() {
    const auto text = keywords_->toPlainText().trimmed();
    if (text == parsedText_) return;
    if (text.isEmpty()) {
      for (int id : suggested_) {
        QSignalBlocker block(symptomBoxes_[id]);
        symptomBoxes_[id]->setChecked(false);
      }
      suggested_.clear();
      parsedText_.clear();
      updateSelection();
    }
    extraction_->hide();
    clearResults();
  });
  connect(match, &QPushButton::clicked, this, &TriagePage::matchKeywords);
  auto* extractShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), keywords_);
  extractShortcut->setContext(Qt::WidgetShortcut);
  connect(extractShortcut, &QShortcut::activated, this, &TriagePage::matchKeywords);

  auto* scroll = new QScrollArea(leftBox);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  symptomBody_ = new QWidget(scroll);
  symptomGrid_ = new QGridLayout(symptomBody_);
  symptomGrid_->setContentsMargins(2, 2, 2, 2);
  symptomGrid_->setVerticalSpacing(5);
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
  auto* rightBox = new QGroupBox(QStringLiteral("推荐科室"), this);
  auto* rightLayout = new QVBoxLayout(rightBox);

  resultTable_ = new QTableWidget(rightBox);
  resultTable_->setObjectName(QStringLiteral("triageResults"));
  setupReadOnlyTable(resultTable_, 0, 6,
                     {QStringLiteral("名次"), QStringLiteral("科室"), QStringLiteral("得分"),
                      QStringLiteral("命中症状"), QStringLiteral("位置"),
                      QStringLiteral("推荐医生")},
                     false);  // 最后一列不拉伸：6 列固定宽度加起来会超出可用宽度
  // 前五列按内容给固定宽度；最后一列吃掉剩余空间并允许换行显示多位医生
  auto* header = resultTable_->horizontalHeader();
  header->setSectionResizeMode(QHeaderView::ResizeToContents);
  header->setSectionResizeMode(3, QHeaderView::Stretch);
  header->setSectionResizeMode(5, QHeaderView::Stretch);
  rightLayout->addWidget(resultTable_, 1);

  // 「去预约该科室」：导诊完直接跳到预约页，并把这个科室筛出来。
  // 旧 ImGui 版每行有个「去预约」小按钮，迁到 Qt 时漏掉了，这里补回来。
  // 除了按钮，双击结果行也能跳 —— 双保险，不用先想清楚该点哪儿。
  goBookingBtn_ = new QPushButton(QStringLiteral("去预约该科室"), rightBox);
  goBookingBtn_->setToolTip(
      QStringLiteral("跳到「在线预约」并筛出该科室的医生（也可以直接双击结果行）"));
  goBookingBtn_->setEnabled(false);
  goBookingBtn_->setObjectName(QStringLiteral("primary"));

  detailLabel_ = makeHint(QStringLiteral("确认症状后，点「开始导诊」查看匹配结果。"));
  detailLabel_->setMinimumHeight(60);
  rightLayout->addWidget(detailLabel_);
  rightLayout->addWidget(goBookingBtn_, 0, Qt::AlignRight);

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
  bool same = symptomBoxes_.size() == want;
  for (int i = 0; same && i < want; ++i)
    same = symptomBoxes_[i]->text() == QString::fromUtf8(h.symptomGraph.symptomName(i));
  if (same) return;
  suggested_.clear();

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

  const int cols = 4;
  for (int i = 0; i < h.symptomGraph.symptomCount(); ++i) {
    auto* cb = new QCheckBox(QString::fromUtf8(h.symptomGraph.symptomName(i)), symptomBody_);
    symptomBoxes_.append(cb);
    symptomGrid_->addWidget(cb, i / cols, i % cols);
    connect(cb, &QCheckBox::toggled, this, [this, i]() {
      suggested_.remove(i);
      updateSelection();
      clearResults();
    });
  }
  symptomGrid_->setRowStretch((h.symptomGraph.symptomCount() + cols - 1) / cols, 1);
}

void TriagePage::refreshPage() {
  buildSymptomChecks();
  // 共享区刷新不清空患者正在填写的症状。
  if (lastResult_.count && keywords_->toPlainText().trimmed() == parsedText_) {
    const int row = resultTable_->currentRow();
    onRunTriage();
    if (row > 0 && row < lastResult_.count) { resultTable_->selectRow(row); onResultClicked(row, 0); }
  }
}

void TriagePage::updateSelection() {
  int count = 0;
  for (const auto* box : symptomBoxes_) if (box->isChecked()) ++count;
  for (auto* box : symptomBoxes_) box->setEnabled(count < kMaxPick || box->isChecked());
  pickedLabel_->setText(QStringLiteral("已选 %1 / %2").arg(count).arg(kMaxPick));
}

void TriagePage::clearResults() {
  selectedDept_ = -1;
  goBookingBtn_->setEnabled(false);
  lastResult_ = TriageResult{};
  resultTable_->setRowCount(0);
  detailLabel_->setText(QStringLiteral("确认症状后，点「开始导诊」查看匹配结果。"));
  detailLabel_->setToolTip(QString());
}

void TriagePage::matchKeywords() {
  const auto text = keywords_->toPlainText().trimmed();
  if (text.size() > kMaxDescription) {
    extraction_->setText(QStringLiteral("描述最多 %1 字，请缩短后再提取。").arg(kMaxDescription));
    extraction_->show();
    clearResults();
    return;
  }
  parsedText_ = text;
  const auto matches = matchSymptomText(db().symptomGraph, parsedText_);
  for (int id : suggested_)
    if (id < symptomBoxes_.size() && !matches.present.contains(id)) {
      QSignalBlocker block(symptomBoxes_[id]);
      symptomBoxes_[id]->setChecked(false);
    }
  QSet<int> remaining;
  QStringList selected, overLimit;
  int count = 0;
  for (const auto* box : symptomBoxes_) if (box->isChecked()) ++count;
  for (int id : matches.present) {
    auto* box = symptomBoxes_[id];
    if (box->isChecked()) {
      if (suggested_.contains(id)) remaining.insert(id);
    } else {
      if (count >= kMaxPick) { overLimit << box->text(); continue; }
      QSignalBlocker block(box);
      box->setChecked(true);
      remaining.insert(id);
      ++count;
    }
    selected << box->text();
  }
  suggested_ = remaining;
  QStringList lines;
  if (!selected.isEmpty()) lines << QStringLiteral("已匹配  %1").arg(selected.join(QStringLiteral("、")));
  if (!matches.excluded.isEmpty()) lines << QStringLiteral("描述为没有  %1").arg(matches.excluded.join(QStringLiteral("、")));
  if (!matches.uncertain.isEmpty()) lines << QStringLiteral("请手动确认  %1").arg(matches.uncertain.join(QStringLiteral("、")));
  if (!overLimit.isEmpty()) lines << QStringLiteral("超过上限  %1").arg(overLimit.join(QStringLiteral("、")));
  if (!matches.unrecognized.isEmpty())
    lines << QStringLiteral("未识别  %1").arg(matches.unrecognized.join(QStringLiteral("、")));
  extraction_->setText(lines.isEmpty() ? QStringLiteral("可以输入症状描述，或直接在下方勾选。") : lines.join(QLatin1Char('\n')));
  extraction_->show();
  updateSelection();
  clearResults();
}

void TriagePage::onClearPicked() {
  keywords_->clear();
  parsedText_.clear();
  suggested_.clear();
  for (auto* box : symptomBoxes_) {
    QSignalBlocker block(box);
    box->setChecked(false);
  }
  extraction_->hide();
  updateSelection();
  clearResults();
}

void TriagePage::onRunTriage() {
  Hospital& h = db();
  const auto text = keywords_->toPlainText().trimmed();
  if (!text.isEmpty() && text != parsedText_) {
    matchKeywords();
    if (text == parsedText_)
      detailLabel_->setText(QStringLiteral("请核对选中项，再点一次「开始导诊」。"));
    return;
  }
  // 收集选中的症状顶点号
  int picked[BipartiteGraph::kMaxSymptoms];
  int n = 0;
  for (int i = 0; i < symptomBoxes_.size() && n < kMaxPick; ++i)
    if (symptomBoxes_[i]->isChecked()) picked[n++] = i;

  if (n == 0) {
    detailLabel_->setText(QStringLiteral("请先勾选至少一个症状。"));
    return;
  }

  updateSelection();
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
        item->setForeground(QColor("#285d48"));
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
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (h.doctors[i].dept != it.dept) continue;
    const Doctor& d = h.doctors[i];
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
  detailLabel_->setText(QStringLiteral("%1\n%2 · 共 %3 名医生")
      .arg(deptName(h, it.dept), next).arg(lines.size()));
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
