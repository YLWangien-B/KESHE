#include "page_triage.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "service_extra.h"

namespace qt {
namespace {
constexpr int kMaxDescription = 240;
constexpr int kColumns = 3;
enum Audience { Unspecified, Adult, Child };
enum ReviewGroup { Included, ToConfirm, Excluded };

QString evidence(const Hospital& h, const TriageItem& item) {
  QStringList terms;
  for (int i = 0; i < item.matchCount; ++i) {
    const int id = item.matched[i];
    terms << QStringLiteral("%1 +%2").arg(QString::fromUtf8(h.symptomGraph.symptomName(id)))
                 .arg(h.symptomGraph.weightOf(id, item.dept));
  }
  return terms.join(QStringLiteral(" · "));
}
}  // namespace

TriagePage::TriagePage(QWidget* parent) : PageBase(parent) {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(20, 16, 20, 14);
  root->setSpacing(12);

  auto* header = new QHBoxLayout;
  header->addWidget(makePageTitle(QStringLiteral("智能导诊")));
  header->addStretch();
  header->addWidget(makeHint(QStringLiteral("就诊人")));
  audience_ = new QComboBox(this);
  audience_->setObjectName(QStringLiteral("triageAudience"));
  audience_->addItems({QStringLiteral("未选择"), QStringLiteral("成人"), QStringLiteral("儿童")});
  audience_->setMinimumWidth(110);
  header->addWidget(audience_);
  root->addLayout(header);

  auto* columns = new QHBoxLayout;
  columns->setSpacing(16);
  auto* left = new QFrame(this);
  left->setObjectName(QStringLiteral("triageInput"));
  left->setStyleSheet(QStringLiteral("#triageInput{background:white;border:1px solid #d9e0d9;border-radius:5px;}"));
  left->setMinimumWidth(350);
  auto* input = new QVBoxLayout(left);
  input->setContentsMargins(14, 12, 14, 12);

  keywords_ = new QPlainTextEdit(left);
  keywords_->setObjectName(QStringLiteral("symptomKeywords"));
  keywords_->setPlaceholderText(QStringLiteral("描述症状，例如「发烧但不咳嗽，嗓子有点疼」"));
  keywords_->setAccessibleName(QStringLiteral("症状描述"));
  keywords_->setFixedHeight(64);
  keywords_->setTabChangesFocus(true);
  input->addWidget(keywords_);
  auto* commands = new QHBoxLayout;
  auto* extract = new QPushButton(QStringLiteral("提取症状"), left);
  toggleList_ = new QPushButton(QStringLiteral("收起全部症状"), left);
  commands->addWidget(extract);
  commands->addStretch();
  commands->addWidget(toggleList_);
  input->addLayout(commands);

  message_ = makeHint(QString());
  message_->setTextFormat(Qt::PlainText);
  message_->hide();
  input->addWidget(message_);
  auto* scroll = new QScrollArea(left);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* review = new QWidget(scroll);
  review->setAutoFillBackground(true);
  QPalette reviewPalette = review->palette();
  reviewPalette.setColor(QPalette::Window, Qt::white);
  review->setPalette(reviewPalette);
  auto* reviewLayout = new QVBoxLayout(review);
  reviewLayout->setContentsMargins(0, 2, 4, 2);
  reviewLayout->setSpacing(8);
  reviewGrid_ = new QGridLayout;
  for (int col = 0; col < kColumns; ++col) reviewGrid_->setColumnStretch(col, 1);
  reviewLayout->addLayout(reviewGrid_);
  const QStringList groups{QStringLiteral("已纳入"), QStringLiteral("待确认"), QStringLiteral("已排除")};
  for (int i = 0; i < groups.size(); ++i) {
    reviewTitles_[i] = makeHint(groups[i]);
    reviewTitles_[i]->setStyleSheet(QStringLiteral("font-weight:600;color:#43594c;"));
  }
  symptomBody_ = new QWidget(review);
  symptomGrid_ = new QGridLayout(symptomBody_);
  symptomGrid_->setContentsMargins(2, 4, 0, 0);
  symptomGrid_->setVerticalSpacing(6);
  reviewLayout->addWidget(symptomBody_);
  reviewLayout->addStretch();
  scroll->setWidget(review);
  input->addWidget(scroll, 1);

  pickedLabel_ = makeHint(QString());
  input->addWidget(pickedLabel_);
  auto* actions = new QHBoxLayout;
  auto* run = new QPushButton(QStringLiteral("开始导诊"), left);
  run->setObjectName(QStringLiteral("primary"));
  auto* reset = new QPushButton(QStringLiteral("清空症状"), left);
  actions->addWidget(run, 1);
  actions->addWidget(reset);
  input->addLayout(actions);
  columns->addWidget(left, 2);

  auto* right = new QWidget(this);
  auto* output = new QVBoxLayout(right);
  output->setContentsMargins(0, 0, 0, 0);
  auto* title = makePageTitle(QStringLiteral("推荐科室"));
  title->setStyleSheet(QStringLiteral("font-size:18px;font-weight:600;color:#20382d;"));
  auto* outputHead = new QHBoxLayout;
  outputHead->addWidget(title, 1);
  auto* scope = makeHint(QString());
  scope->setWordWrap(false);
  outputHead->addWidget(scope);
  scope->hide();
  output->addLayout(outputHead);
  results_ = new QStackedWidget(right);
  resultEmpty_ = makeHint(QString());
  resultEmpty_->setAlignment(Qt::AlignCenter);
  resultEmpty_->setStyleSheet(QStringLiteral("QLabel{background:white;border:1px solid #d9e0d9;border-radius:5px;padding:24px;color:#54665c;}"));
  results_->addWidget(resultEmpty_);
  resultTable_ = new QTableWidget(right);
  resultTable_->setObjectName(QStringLiteral("triageResults"));
  setupReadOnlyTable(resultTable_, 0, 4, {QStringLiteral("科室"), QStringLiteral("匹配依据"),
                      QStringLiteral("得分"), QStringLiteral("最早可约")}, false);
  resultTable_->setWordWrap(true);
  auto* tableHeader = resultTable_->horizontalHeader();
  tableHeader->setSectionResizeMode(QHeaderView::ResizeToContents);
  tableHeader->setSectionResizeMode(1, QHeaderView::Stretch);
  results_->addWidget(resultTable_);
  output->addWidget(results_, 1);
  detailLabel_ = makeHint(QString());
  detailLabel_->setTextFormat(Qt::PlainText);
  output->addWidget(detailLabel_);
  goBookingBtn_ = new QPushButton(QStringLiteral("去预约该科室"), right);
  goBookingBtn_->setObjectName(QStringLiteral("primary"));
  output->addWidget(goBookingBtn_, 0, Qt::AlignRight);
  output->addWidget(makeHint(QStringLiteral("得分来自样例词表中的关联权重，仅供挂号参考。")));
  columns->addWidget(right, 3);
  root->addLayout(columns, 1);

  connect(extract, &QPushButton::clicked, this, &TriagePage::matchKeywords);
  auto* shortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), keywords_);
  shortcut->setContext(Qt::WidgetShortcut);
  connect(shortcut, &QShortcut::activated, this, &TriagePage::matchKeywords);
  connect(toggleList_, &QPushButton::clicked, this, [this]() {
    const bool open = symptomBody_->isHidden();
    symptomBody_->setVisible(open);
    toggleList_->setText(open ? QStringLiteral("收起全部症状") : QStringLiteral("查看全部症状"));
  });
  connect(keywords_, &QPlainTextEdit::textChanged, this, [this]() {
    const auto text = keywords_->toPlainText().trimmed();
    // 清空原描述后，后续重新输入的症状不应继承上一回的排除。
    if (text.isEmpty()) dismissed_.clear();
    if (text == parsedText_) return;
    for (int id : suggested_) {
      QSignalBlocker block(symptomBoxes_[id]);
      symptomBoxes_[id]->setChecked(false);
    }
    suggested_.clear();
    parsedText_.clear();
    matches_ = {};
    message_->hide();
    updateReview();
    clearResults();
    if (!text.isEmpty()) resultEmpty_->setText(QStringLiteral("先提取新描述，再核对要用于推荐的症状。"));
  });
  connect(audience_, &QComboBox::currentIndexChanged, this, [this, scope](int category) {
    scope->setText(category == Adult ? QStringLiteral("成人 · 隐藏儿科") : QStringLiteral("儿童 · 有匹配时儿科优先"));
    scope->setVisible(category != Unspecified);
    if (lastResult_.pickedCount) showResults(-1);
  });
  connect(run, &QPushButton::clicked, this, &TriagePage::runTriage);
  connect(reset, &QPushButton::clicked, this, &TriagePage::clearPicked);
  connect(resultTable_, &QTableWidget::currentCellChanged, this, [this](int row) { showDepartment(row); });
  connect(goBookingBtn_, &QPushButton::clicked, this, &TriagePage::goBooking);
  connect(resultTable_, &QTableWidget::cellDoubleClicked, this, [this](int row) {
    showDepartment(row);
    goBooking();
  });

  buildSymptomChecks();
  clearResults();
}

void TriagePage::buildSymptomChecks() {
  const auto& graph = db().symptomGraph;
  bool same = symptomBoxes_.size() == graph.symptomCount();
  for (int i = 0; same && i < graph.symptomCount(); ++i)
    same = symptomBoxes_[i]->text() == QString::fromUtf8(graph.symptomName(i));
  if (same) return;

  while (auto* item = reviewGrid_->takeAt(0)) delete item;
  for (auto* control : reviewButtons_) delete control;
  reviewButtons_.clear();
  for (auto* box : symptomBoxes_) delete box;
  symptomBoxes_.clear();
  suggested_.clear();
  dismissed_.clear();
  parsedText_.clear();
  matches_ = {};
  message_->hide();
  for (int i = 0; i < graph.symptomCount(); ++i) {
    const auto name = QString::fromUtf8(graph.symptomName(i));
    auto* box = new QCheckBox(name, symptomBody_);
    symptomGrid_->addWidget(box, i / kColumns, i % kColumns);
    symptomBoxes_.append(box);
    auto* token = new QPushButton(reviewGrid_->parentWidget());
    token->setObjectName(QStringLiteral("symptomReview_%1").arg(i));
    token->hide();
    reviewButtons_.append(token);
    connect(token, &QPushButton::clicked, this, [box]() {
      if (box->isEnabled()) box->toggle();
    });
    connect(box, &QCheckBox::toggled, this, [this, i](bool selected) {
      suggested_.remove(i);
      if (selected) dismissed_.remove(i);
      else dismissed_.insert(i);
      updateReview();
      clearResults();
    });
  }
  updateReview();
  clearResults();
}

void TriagePage::refreshPage() {
  shared::Lock lock;
  buildSymptomChecks();
  if (lastResult_.pickedCount) showResults(selectedDept_);
}

void TriagePage::clearResults() {
  selectedDept_ = -1;
  lastResult_ = {};
  QSignalBlocker block(resultTable_);
  resultTable_->setRowCount(0);
  results_->setCurrentWidget(resultEmpty_);
  resultEmpty_->setText(QStringLiteral("确认症状后，点「开始导诊」查看匹配科室与可约时间。"));
  detailLabel_->hide();
  goBookingBtn_->hide();
}

void TriagePage::updateReview() {
  QVector<int> rows[3];
  for (int i = 0; i < symptomBoxes_.size(); ++i) {
    if (symptomBoxes_[i]->isChecked()) rows[Included].append(i);
    else if (matches_.excluded.contains(i) || (dismissed_.contains(i) &&
        (matches_.present.contains(i) || matches_.uncertain.contains(i))))
      rows[Excluded].append(i);
    else if (matches_.uncertain.contains(i) || matches_.present.contains(i)) rows[ToConfirm].append(i);
  }
  const int count = static_cast<int>(rows[Included].size());
  for (auto* box : symptomBoxes_) box->setEnabled(count < kMaxPickedSymptom || box->isChecked());
  pickedLabel_->setText(count < kMaxPickedSymptom
      ? QStringLiteral("已纳入 %1 / %2 项").arg(count).arg(kMaxPickedSymptom)
      : QStringLiteral("已纳入 %1 项。移除一项后可继续添加。").arg(count));

  auto* focused = qobject_cast<QPushButton*>(QApplication::focusWidget());
  while (auto* item = reviewGrid_->takeAt(0)) delete item;
  for (auto* title : reviewTitles_) title->hide();
  for (auto* token : reviewButtons_) token->hide();
  int row = 0;
  for (int group = 0; group < 3; ++group) {
    if (rows[group].isEmpty()) continue;
    reviewGrid_->addWidget(reviewTitles_[group], row++, 0, 1, kColumns);
    reviewTitles_[group]->show();
    int col = 0;
    for (int id : rows[group]) {
      auto* token = reviewButtons_[id];
      const auto name = symptomBoxes_[id]->text();
      token->setText(name + (group == Included ? QStringLiteral("  ×") : QStringLiteral("  +")));
      token->setAccessibleName((group == Included ? QStringLiteral("移除 ") : QStringLiteral("纳入 ")) + name);
      token->setEnabled(symptomBoxes_[id]->isEnabled());
      token->setStyleSheet(group == Included ? QStringLiteral("QPushButton:enabled{background:#e7efe6;color:#214c39;}")
          : group == ToConfirm ? QStringLiteral("QPushButton:enabled{background:#faf0dc;color:#73501d;}")
                               : QStringLiteral("QPushButton:enabled{background:#f3f4f1;color:#54665c;}"));
      reviewGrid_->addWidget(token, row, col);
      token->show();
      if (++col == kColumns) { ++row; col = 0; }
    }
    if (col > 0) ++row;
  }
  if (focused && reviewButtons_.contains(focused) && focused->isVisible() && focused->isEnabled())
    focused->setFocus(Qt::OtherFocusReason);
}

void TriagePage::matchKeywords() {
  const auto text = keywords_->toPlainText().trimmed();
  if (text.size() > kMaxDescription) {
    message_->setText(QStringLiteral("描述最多 %1 字，请缩短后重试。").arg(kMaxDescription));
    message_->show();
    return;
  }
  parsedText_ = text;
  matches_ = matchSymptomText(db().symptomGraph, text);
  int count = 0;
  for (const auto* box : symptomBoxes_) if (box->isChecked()) ++count;
  for (int id : matches_.present) {
    auto* box = symptomBoxes_[id];
    if (count >= kMaxPickedSymptom || dismissed_.contains(id) || box->isChecked()) continue;
    QSignalBlocker block(box);
    box->setChecked(true);
    suggested_.insert(id);
    ++count;
  }
  if (matches_.unrecognized.isEmpty()) message_->hide();
  else {
    message_->setText(QStringLiteral("未识别：%1").arg(matches_.unrecognized.join(QStringLiteral("、"))));
    message_->show();
  }
  const bool any = !(matches_.present.isEmpty() && matches_.excluded.isEmpty() && matches_.uncertain.isEmpty());
  symptomBody_->setVisible(!any);
  toggleList_->setText(any ? QStringLiteral("查看全部症状") : QStringLiteral("收起全部症状"));
  updateReview();
  clearResults();
}

void TriagePage::clearPicked() {
  {
    QSignalBlocker block(keywords_);
    keywords_->clear();
  }
  parsedText_.clear();
  suggested_.clear();
  dismissed_.clear();
  matches_ = {};
  for (auto* box : symptomBoxes_) {
    QSignalBlocker block(box);
    box->setChecked(false);
  }
  message_->hide();
  symptomBody_->show();
  toggleList_->setText(QStringLiteral("收起全部症状"));
  updateReview();
  clearResults();
}

void TriagePage::runTriage() {
  const auto draft = keywords_->toPlainText().trimmed();
  if (draft != parsedText_) {
    matchKeywords();
    if (draft == parsedText_)
      resultEmpty_->setText(QStringLiteral("请核对已纳入的症状，再点一次「开始导诊」。"));
    return;
  }
  lastResult_ = {};
  for (int i = 0; i < symptomBoxes_.size(); ++i)
    if (symptomBoxes_[i]->isChecked()) lastResult_.picked[lastResult_.pickedCount++] = i;
  if (!lastResult_.pickedCount) {
    resultEmpty_->setText(QStringLiteral("请先纳入至少一个症状。"));
    return;
  }
  showResults(-1);
}

void TriagePage::showResults(int keepDept) {
  shared::Lock lock;
  const auto& h = db();
  const int pediatric = h.findDeptByName("儿科");
  const int category = audience_->currentIndex();
  lastResult_ = Triage::run(h, lastResult_.picked, lastResult_.pickedCount,
                           category == Adult ? pediatric : -1, category == Child ? pediatric : -1);

  QSignalBlocker block(resultTable_);
  resultTable_->setRowCount(lastResult_.count);
  if (!lastResult_.count) {
    results_->setCurrentWidget(resultEmpty_);
    resultEmpty_->setText(category == Adult ? QStringLiteral("暂无符合成人筛选的科室。请核对症状或向分诊台咨询。")
                                           : QStringLiteral("词表中暂无匹配科室。请核对症状或向分诊台咨询。"));
    detailLabel_->hide();
    goBookingBtn_->hide();
    selectedDept_ = -1;
    return;
  }
  int selected = 0;
  for (int row = 0; row < lastResult_.count; ++row) {
    const auto& item = lastResult_.items[row];
    BookingOps::Choice first{};
    const bool available = !h.bookings.full() && BookingOps::choices(h, state().patient, item.dept, &first, 1);
    const QStringList cells{deptName(h, item.dept), evidence(h, item), QString::number(item.score),
        available ? timeText(first.day, first.slot) : QStringLiteral("近期暂无")};
    for (int i = 0; i < cells.size(); ++i) {
      auto* cell = new QTableWidgetItem(cells[i]);
      cell->setToolTip(cells[i]);
      if (i > 1) cell->setTextAlignment(Qt::AlignCenter);
      resultTable_->setItem(row, i, cell);
    }
    if (item.dept == keepDept) selected = row;
  }
  results_->setCurrentWidget(resultTable_);
  resultTable_->resizeRowsToContents();
  resultTable_->setCurrentCell(selected, 0);
  showDepartment(selected);
}

void TriagePage::showDepartment(int row) {
  if (row < 0 || row >= lastResult_.count) return;
  const auto& h = db();
  const auto& item = lastResult_.items[row];
  selectedDept_ = item.dept;
  BookingOps::Choice first{};
  const bool available = !h.bookings.full() && BookingOps::choices(h, state().patient, item.dept, &first, 1);
  const auto where = QString::fromUtf8(h.depts[item.dept].location);
  QString detail = available ? QStringLiteral("%1 · %2 · %3").arg(timeText(first.day, first.slot),
                             doctorName(h, first.doctor), where) : QStringLiteral("本周暂无可约时段 · %1").arg(where);
  const int pediatric = h.findDeptByName("儿科");
  if (audience_->currentIndex() == Child && item.dept != pediatric)
    detail += QStringLiteral("\n如为儿童预约，请先向分诊台确认该科室接诊范围。");
  detailLabel_->setText(detail);
  detailLabel_->show();
  goBookingBtn_->setText(available ? QStringLiteral("去预约该科室") : QStringLiteral("查看科室排班"));
  goBookingBtn_->show();
}

void TriagePage::goBooking() {
  if (selectedDept_ < 0) return;
  state().jumpDept = selectedDept_;
  if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_BOOK);
}
}  // namespace qt
