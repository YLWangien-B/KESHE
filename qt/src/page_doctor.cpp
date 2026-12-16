// 医生查询同时应用科室、职称、关键词和可预约条件。保留选中的医生编号。
#include "page_doctor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QVBoxLayout>

#include "qt_app.h"
#include "qt_common.h"
#include "qt_role.h"
#include "service_extra.h"

namespace qt {
namespace {
int firstSlot(const Hospital& h, int doc) {
  if (h.bookings.full()) return -1;
  const int today = ClinicCalendar::today();
  for (int d = today; d < today + ClinicCalendar::kDays; ++d)
    for (int s = 0; s < 2; ++s)
      if (h.remaining(doc, d, s) > 0 &&
          (!isPatient() || !BookingOps::sameSlotConflict(h, state().patient, d, s)))
        return d * 2 + s;
  return -1;
}
}

DoctorPage::DoctorPage(QWidget* parent) : PageBase(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->addWidget(makePageTitle(QStringLiteral("医生查询")));
  layout->addWidget(makeHint(isPatient() ? QStringLiteral("可同时筛选科室和职称。最早可约时间已排除与你的预约冲突的时段。")
                                        : QStringLiteral("可同时筛选科室和职称，双击医生进入排班管理。")));
  auto* filters = new QHBoxLayout;
  deptCombo_ = new QComboBox(this);
  titleCombo_ = new QComboBox(this);
  keywordEdit_ = new QLineEdit(this);
  keywordEdit_->setObjectName(QStringLiteral("doctorSearch"));
  keywordEdit_->setPlaceholderText(QStringLiteral("输入姓名、编号、擅长领域或诊室号"));
  keywordEdit_->setClearButtonEnabled(true);
  available_ = new QCheckBox(QStringLiteral("只看可约"), this);
  auto* reset = new QPushButton(QStringLiteral("重置"), this);
  filters->addWidget(deptCombo_);
  filters->addWidget(titleCombo_);
  filters->addWidget(keywordEdit_, 1);
  filters->addWidget(available_);
  filters->addWidget(reset);
  layout->addLayout(filters);
  table_ = new QTableWidget(this);
  setupReadOnlyTable(table_, 0, 8,
      {QStringLiteral("编号"), QStringLiteral("姓名"), QStringLiteral("科室"), QStringLiteral("职称"),
       QStringLiteral("擅长领域"), QStringLiteral("诊室"), QStringLiteral("评分"), QStringLiteral("最早可约")}, false);
  table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
  table_->horizontalHeader()->setMinimumSectionSize(60);
  layout->addWidget(table_, 1);

  auto* actions = new QHBoxLayout;
  countLabel_ = makeHint(QString());
  auto* route = new QPushButton(QStringLiteral("从一楼电梯口导航"), this);
  auto* schedule = new QPushButton(isPatient() ? QStringLiteral("查看所选医生的排班") : QStringLiteral("管理所选医生的排班"), this);
  schedule->setObjectName(QStringLiteral("primary"));
  actions->addWidget(countLabel_, 1);
  actions->addWidget(route);
  actions->addWidget(schedule);
  layout->addLayout(actions);

  auto select = [this, route, schedule]() {
    const int doc = selectedDoctor();
    schedule->setEnabled(doc >= 0);
    route->setEnabled(doc >= 0 && db().doctors[doc].room >= 0 && db().findRoom("RA100") >= 0);
  };
  connect(table_, &QTableWidget::itemSelectionChanged, this, select);
  select();
  connect(route, &QPushButton::clicked, this, [this]() {
    const int doc = selectedDoctor();
    if (doc < 0) return;
    auto& st = state();
    st.routeFrom = db().findRoom("RA100");
    st.routeTo = db().doctors[doc].room;
    if (st.routeFrom < 0 || st.routeTo < 0) return;
    st.jumpToRoom = true;
    st.routeValid = false;
    if (auto* w = qobject_cast<MainWindow*>(window())) w->switchPage(PAGE_ROUTE);
  });
  auto open = [this]() {
    const int doc = selectedDoctor();
    auto* w = qobject_cast<MainWindow*>(window());
    if (doc < 0 || !w) return;
    auto& st = state();
    if (isAdmin()) {
      st.scheduleDoctor = doc;
      w->switchPage(PAGE_SCHEDULE);
    } else {
      const int key = qMax(0, firstSlot(db(), doc));
      st.jumpToBooking = true;
      st.jumpDoctor = doc;
      st.jumpDay = key / 2;
      st.jumpSlot = key % 2;
      w->switchPage(PAGE_BOOK);
    }
  };
  connect(schedule, &QPushButton::clicked, this, open);
  connect(table_, &QTableWidget::cellDoubleClicked, this, open);
  connect(reset, &QPushButton::clicked, this, [this]() {
    QSignalBlocker a(deptCombo_), b(titleCombo_), c(keywordEdit_), d(available_);
    deptCombo_->setCurrentIndex(0);
    titleCombo_->setCurrentIndex(0);
    keywordEdit_->clear();
    available_->setChecked(false);
    runQuery();
  });
  connect(keywordEdit_, &QLineEdit::textChanged, this, &DoctorPage::runQuery);
  connect(deptCombo_, &QComboBox::currentIndexChanged, this, &DoctorPage::runQuery);
  connect(titleCombo_, &QComboBox::currentIndexChanged, this, &DoctorPage::runQuery);
  connect(available_, &QCheckBox::toggled, this, &DoctorPage::runQuery);
}

int DoctorPage::selectedDoctor() const {
  const auto* item = table_->item(table_->currentRow(), 0);
  if (!item || !item->isSelected()) return -1;
  const int doc = item->data(Qt::UserRole).toInt();
  return doc >= 0 && doc < db().doctors.size() ? doc : -1;
}

void DoctorPage::refreshPage() {
  const Hospital& h = db();
  QSignalBlocker b1(deptCombo_), b2(titleCombo_);
  const auto dept = deptCombo_->currentText(), title = titleCombo_->currentText();
  deptCombo_->clear();
  deptCombo_->addItem(QStringLiteral("全部科室"));
  for (int i = 0; i < h.depts.size(); ++i) deptCombo_->addItem(deptName(h, i));
  titleCombo_->clear();
  titleCombo_->addItem(QStringLiteral("全部职称"));
  for (int i = 0; i < h.doctors.size(); ++i) {
    const QString t = QString::fromUtf8(h.doctors[i].title);
    if (titleCombo_->findText(t) < 0) titleCombo_->addItem(t);
  }
  deptCombo_->setCurrentIndex(qMax(0, deptCombo_->findText(dept)));
  titleCombo_->setCurrentIndex(qMax(0, titleCombo_->findText(title)));
  runQuery();
}

void DoctorPage::runQuery() {
  const Hospital& h = db();
  const int dept = deptCombo_->currentIndex() - 1;
  const QString keyword = keywordEdit_->text().trimmed();
  const int keep = selectedDoctor();
  const int scroll = table_->verticalScrollBar()->value();
  table_->clearSelection();
  table_->setRowCount(0);
  int restore = -1;
  for (int i = 0; i < h.doctors.size(); ++i) {
    const auto& d = h.doctors[i];
    if (dept >= 0 && dept != d.dept) continue;
    if (titleCombo_->currentIndex() > 0 && titleCombo_->currentText() != QString::fromUtf8(d.title)) continue;
    const auto room = roomLabel(h, d.room);
    const QStringList text = {QString::fromUtf8(d.code), QString::fromUtf8(d.name), deptName(h, d.dept),
                              QString::fromUtf8(d.title), QString::fromUtf8(d.skill), room};
    if (!keyword.isEmpty() && !text.join(QLatin1Char(' ')).contains(keyword, Qt::CaseInsensitive)) continue;
    const int key = firstSlot(h, i);
    if (key < 0 && available_->isChecked()) continue;
    QStringList cells = text.mid(0, 5);
    cells << (d.room < 0 ? QStringLiteral("待安排") : QString::fromUtf8(h.rooms[d.room].code))
          << (d.rankCount > 0 ? QStringLiteral("%1 分（%2 人）").arg(QString::number(double(d.rankSum) / d.rankCount, 'f', 1)).arg(d.rankCount)
                              : QStringLiteral("暂无评价"))
          << (key < 0 ? QStringLiteral("暂无可约") : timeText(key / 2, key % 2));
    const int row = table_->rowCount();
    table_->insertRow(row);
    if (keep == i) restore = row;
    for (int col = 0; col < cells.size(); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      item->setData(Qt::UserRole, i);
      item->setToolTip(col == 5 ? room : cells[col]);
      if (col == 7) item->setForeground(QColor(key < 0 ? "#526359" : "#2d644e"));
      table_->setItem(row, col, item);
    }
  }
  if (restore >= 0) table_->selectRow(restore);
  table_->verticalScrollBar()->setValue(scroll);
  countLabel_->setText(table_->rowCount() ? QStringLiteral("共 %1 名医生").arg(table_->rowCount())
      : QStringLiteral("没有符合条件的医生，可清空关键词或重置筛选。"));
}
}  // namespace qt
