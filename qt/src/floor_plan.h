#pragma once

#include <QGraphicsView>
#include <QPointF>
#include <QVector>
#include "model.h"

class QGraphicsEllipseItem;
class QVariantAnimation;

namespace qt {

class FloorPlanView : public QGraphicsView {
  Q_OBJECT

 public:
  explicit FloorPlanView(QWidget* parent = nullptr);
  void rebuild();
  void setShowCode(bool on);

  bool hasPlayback() const { return !segments_.isEmpty(); }
  bool isPlaying() const;
  bool isPaused() const;
  int currentStep() const;
  void togglePlayback();
  void seekStep(int step);

 Q_SIGNALS:
  void roomClicked(int roomIndex, bool shift);
  void playbackChanged(int step, bool playing, bool atEnd);

 protected:
  void mousePressEvent(QMouseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;

 private:
  struct Segment {
    QVector<QPointF> vertices;
    bool transfer = false;
  };

  void fitScene();
  void placeMarker(qreal position);
  void publishPlayback();
  QVector<Segment> segments_;
  QVector<int> routeRooms_;
  QPointF doors_[kMaxRoom]{};
  qreal zoom_ = 1.0;
  QVariantAnimation* playback_ = nullptr;
  QGraphicsEllipseItem* marker_ = nullptr;
  bool showCode_ = true;
};

}  // namespace qt
