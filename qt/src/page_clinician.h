#pragma once

#include "qt_widgets.h"

class QComboBox;
class QLabel;
class QTableWidget;

namespace qt {

class ClinicianRosterPage : public PageBase {
 public:
  explicit ClinicianRosterPage(QWidget* parent = nullptr);
  void refreshPage() override;

 private:
  QComboBox* weeks_ = nullptr;
  QLabel* identity_ = nullptr;
  QLabel* summary_ = nullptr;
  QTableWidget* roster_ = nullptr;
};

}  // namespace qt
