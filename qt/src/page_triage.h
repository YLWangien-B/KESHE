#pragma once

#include <QSet>

#include "qt_widgets.h"
#include "symptom_text.h"

class QCheckBox;
class QComboBox;
class QGridLayout;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;

namespace qt {

class TriagePage : public PageBase {
  Q_OBJECT

 public:
  explicit TriagePage(QWidget* parent = nullptr);
  void refreshPage() override;

 private:
  void buildSymptomChecks();
  void matchKeywords();
  void clearPicked();
  void updateReview();
  void clearResults();
  void runTriage();
  void showResults(int keepDept);
  void showDepartment(int row);
  void goBooking();

  QPlainTextEdit* keywords_ = nullptr;
  QComboBox* audience_ = nullptr;
  QLabel* message_ = nullptr;
  QLabel* pickedLabel_ = nullptr;
  QWidget* symptomBody_ = nullptr;
  QGridLayout* symptomGrid_ = nullptr;
  QGridLayout* reviewGrid_ = nullptr;
  QLabel* reviewTitles_[3]{};
  QPushButton* toggleList_ = nullptr;
  QVector<QCheckBox*> symptomBoxes_;
  QVector<QPushButton*> reviewButtons_;
  SymptomMatches matches_;
  QString parsedText_;
  QSet<int> suggested_;
  QSet<int> dismissed_;

  QStackedWidget* results_ = nullptr;
  QTableWidget* resultTable_ = nullptr;
  QLabel* resultEmpty_ = nullptr;
  QLabel* detailLabel_ = nullptr;
  QPushButton* goBookingBtn_ = nullptr;
  int selectedDept_ = -1;
  TriageResult lastResult_{};
};

}  // namespace qt
