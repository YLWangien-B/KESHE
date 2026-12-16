/* =============================================================================
 *  page_doctor.h  —  医生查询页
 * ========================================================================== */
#pragma once

#include "qt_widgets.h"

class QComboBox;
class QCheckBox;
class QLineEdit;
class QLabel;
class QTableWidget;

namespace qt {

// 组合筛选与预约、就诊路线、排班管理直达
class DoctorPage : public PageBase {
  Q_OBJECT

 public:
  explicit DoctorPage(QWidget* parent = nullptr);
  void refreshPage() override;

 private Q_SLOTS:
  void runQuery();

 private:
  int selectedDoctor() const;
  QCheckBox* available_ = nullptr;
  QComboBox* deptCombo_ = nullptr;
  QComboBox* titleCombo_ = nullptr;
  QLineEdit* keywordEdit_ = nullptr;
  QLabel* countLabel_ = nullptr;
  QTableWidget* table_ = nullptr;
};

}  // namespace qt
