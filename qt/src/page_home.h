#pragma once

#include "qt_widgets.h"

class QLabel;
class QPushButton;
class QGridLayout;

namespace qt {

class HomePage : public PageBase {
  Q_OBJECT

 public:
  explicit HomePage(QWidget* parent = nullptr);
  void refreshPage() override;

 private:
  void refreshDepartments();
  void refreshVisit();
  void openNextAction();

  QGridLayout* departments_ = nullptr;
  QVector<QPushButton*> deptButtons_;
  QLabel* deptEmpty_ = nullptr;
  QLabel* greetLabel_ = nullptr;
  QLabel* visitTitle_ = nullptr;
  QLabel* visitDetail_ = nullptr;
  QPushButton* mainAction_ = nullptr;
  QPushButton* secondaryAction_ = nullptr;
  int nextPage_ = PAGE_TRIAGE;
  int activeBooking_ = -1;
  int nextBooking_ = -1;
  int secondaryPage_ = PAGE_BOOK;
  bool readNotices_ = false;
};

}  // namespace qt
