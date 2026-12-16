#include "floor_plan.h"

#include <QGraphicsEllipseItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QHideEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QVariantAnimation>
#include <QWheelEvent>

#include "qt_common.h"
#include "qt_state.h"

namespace qt {
namespace {
constexpr int kRoomIndex = 0;
constexpr int kRouteSegment = 1;
constexpr qreal kLeft = 124;
constexpr qreal kRoomWidth = 82;
constexpr qreal kRoomHeight = 58;
constexpr qreal kPitch = 88;
constexpr qreal kFloorHeight = 132;
constexpr qreal kWalkway = 87;
constexpr qreal kTop = 22;
const QColor kWalk("#166e62");
const QColor kTransfer("#7658a0");

void label(QGraphicsScene* scene, QGraphicsItem* parent, const QString& text,
           const QRectF& rect, int size, const QColor& color, bool bold = false) {
  auto* item = new QGraphicsSimpleTextItem(text, parent);
  QFont font(QStringLiteral("Microsoft YaHei UI"));
  font.setPixelSize(size);
  font.setBold(bold);
  item->setFont(font);
  item->setBrush(color);
  item->setText(QFontMetrics(font).elidedText(text, Qt::ElideRight, qFloor(rect.width())));
  item->setPos(rect.left() + (rect.width() - item->boundingRect().width()) / 2,
               rect.top() + (rect.height() - item->boundingRect().height()) / 2);
  if (!parent) scene->addItem(item);
}

qreal length(const QVector<QPointF>& vertices) {
  qreal result = 0;
  for (qsizetype i = 1; i < vertices.size(); ++i)
    result += QLineF(vertices[i - 1], vertices[i]).length();
  return result;
}

QPointF positionOn(const QVector<QPointF>& vertices, qreal ratio) {
  qreal remaining = length(vertices) * ratio;
  for (qsizetype i = 1; i < vertices.size(); ++i) {
    QLineF part(vertices[i - 1], vertices[i]);
    const auto span = part.length();
    if (span > 0 && remaining <= span) return part.pointAt(remaining / span);
    remaining -= span;
  }
  return vertices.last();
}

QPen routePen(const QColor& color, qreal width, Qt::PenStyle style = Qt::SolidLine) {
  return QPen(color, width, style, Qt::RoundCap, Qt::RoundJoin);
}
}  // namespace

FloorPlanView::FloorPlanView(QWidget* parent) : QGraphicsView(parent) {
  setObjectName(QStringLiteral("floorPlan"));
  setScene(new QGraphicsScene(this));
  setRenderHint(QPainter::Antialiasing);
  setBackgroundBrush(QColor("#eef1ec"));
  setFrameShape(QFrame::NoFrame);
  setDragMode(QGraphicsView::ScrollHandDrag);
  setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
  playback_ = new QVariantAnimation(this);
  connect(playback_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
    const auto previousStep = marker_ ? marker_->data(kRouteSegment).toInt() : 0;
    placeMarker(v.toReal());
    if (previousStep != currentStep()) publishPlayback();
  });
  connect(playback_, &QVariantAnimation::finished, this, &FloorPlanView::publishPlayback);
}

void FloorPlanView::setShowCode(bool on) { showCode_ = on; }

void FloorPlanView::rebuild() {
  const auto& h = db();
  const auto& st = state();
  QVector<int> rooms;
  if (st.routeValid && st.route.found)
    for (int i = 0; i < st.route.stepCount; ++i) rooms.append(st.route.steps[i]);
  const bool same = rooms == routeRooms_;
  if (!same) zoom_ = 1;
  const int time = same ? playback_->currentTime() : 0;
  const bool playing = same && isPlaying();
  QSignalBlocker block(playback_);
  playback_->stop();
  routeRooms_ = rooms;
  segments_.clear();
  marker_ = nullptr;
  scene()->clear();

  int width = 0, floors = 0;
  for (int floor = 0; floor < kMaxFloor; ++floor) {
    int count = 0;
    for (int i = 0; i < h.rooms.size(); ++i) if (h.rooms[i].floor == floor) ++count;
    if (count) { width = qMax(width, count); floors = floor + 1; }
  }
  if (!floors) { publishPlayback(); return; }
  const qreal last = kLeft + (width - 1) * kPitch + kRoomWidth;
  for (int floor = 0; floor < floors; ++floor) {
    QVector<int> indices;
    for (int i = 0; i < h.rooms.size(); ++i) {
      if (h.rooms[i].floor != floor) continue;
      int pos = static_cast<int>(indices.size());
      while (pos > 0 && h.rooms[indices[pos - 1]].node > h.rooms[i].node) --pos;
      indices.insert(pos, i);
    }
    if (indices.isEmpty()) continue;
    const qreal y = kTop + floor * kFloorHeight;
    scene()->addRect(22, y - 9, last - 9, 112, QPen(QColor("#d8e1d8")), Qt::white);
    label(scene(), nullptr, floorText(floor), QRectF(29, y + 12, 86, 29), 16, QColor("#3f574c"), true);
    scene()->addLine(kLeft, y + kWalkway, last, y + kWalkway, routePen(QColor("#e0e7df"), 13));

    for (int col = 0; col < indices.size(); ++col) {
      const int index = indices[col];
      const auto& r = h.rooms[index];
      const auto name = QString::fromUtf8(r.name);
      const auto code = QString::fromUtf8(r.code);
      const auto dept = r.dept >= 0 ? deptName(h, r.dept)
          : name.contains(QStringLiteral("电梯")) ? QStringLiteral("电梯口")
          : name.contains(QStringLiteral("楼梯")) ? QStringLiteral("楼梯口") : QStringLiteral("备用诊室");
      const qreal x = kLeft + col * kPitch;
      const bool from = st.routeFrom == index, to = st.routeTo == index;
      const bool visited = rooms.contains(index);
      const QColor edge = r.dept >= 0 ? deptColor(r.dept).darker(116) : QColor("#7a857b");
      const QColor emphasized = from ? kWalk : to ? QColor("#9b432e") : kWalk;
      auto* box = scene()->addRect(x, y, kRoomWidth, kRoomHeight,
          QPen(from || to || visited ? emphasized : QColor("#d7e1d8"), from || to ? 2 : 1),
          from || to || visited ? QColor("#e8f1e9") : QColor("#f8faf7"));
      box->setData(kRoomIndex, index);
      box->setCursor(Qt::PointingHandCursor);
      box->setToolTip(code + QStringLiteral("  ") + name);
      auto* band = new QGraphicsRectItem(x + 1, y + 1, kRoomWidth - 2, 4, box);
      band->setPen(Qt::NoPen);
      band->setBrush(edge);
      label(scene(), box, showCode_ ? code : dept, QRectF(x + 3, y + 6, kRoomWidth - 6, 25), 18, QColor("#243f34"), true);
      label(scene(), box, showCode_ ? dept : code, QRectF(x + 3, y + 30, kRoomWidth - 6, 22), 13, QColor("#49645a"));
      doors_[index] = QPointF(x + kRoomWidth / 2, y + kRoomHeight + 2);
      const QPointF lane(doors_[index].x(), y + kWalkway);
      scene()->addLine(QLineF(doors_[index], lane), routePen(QColor("#d9e3da"), 3));
      if (from || to) {
        auto* tag = scene()->addEllipse(x - 6, y - 6, 24, 24, QPen(Qt::white, 1.5), emphasized);
        tag->setData(kRoomIndex, index);
        tag->setZValue(4);
        label(scene(), tag, from ? QStringLiteral("起") : QStringLiteral("终"),
              QRectF(x - 6, y - 6, 24, 24), 13, Qt::white, true);
      }
    }
  }

  for (qsizetype i = 1; i < rooms.size(); ++i) {
    const int a = rooms[i - 1], b = rooms[i];
    const auto& from = h.rooms[a];
    const auto& to = h.rooms[b];
    const QPointF start = doors_[a], end = doors_[b];
    const QPointF startLane(start.x(), start.y() + kWalkway - kRoomHeight - 2);
    const QPointF endLane(end.x(), end.y() + kWalkway - kRoomHeight - 2);
    Segment segment;
    segment.transfer = from.floor != to.floor;
    segment.vertices << start << startLane;
    if (segment.transfer) {
      // 换层线沿平面图外侧走，避免穿过其他楼层的房间。
      const bool lift = QString::fromUtf8(from.name).contains(QStringLiteral("电梯"));
      const qreal rail = lift ? 11 : last + 30;
      segment.vertices << QPointF(rail, startLane.y()) << QPointF(rail, endLane.y());
    }
    segment.vertices << endLane << end;
    segments_.append(segment);
    QPainterPath path(start);
    QLineF direction;
    for (qsizetype j = 1; j < segment.vertices.size(); ++j) {
      path.lineTo(segment.vertices[j]);
      const QLineF edge(segment.vertices[j - 1], segment.vertices[j]);
      if (edge.length() > direction.length()) direction = edge;
    }
    const auto pen = routePen(segment.transfer ? kTransfer : kWalk, 5,
                              segment.transfer ? Qt::DashLine : Qt::SolidLine);
    scene()->addPath(path, routePen(Qt::white, 9))->setZValue(1);
    auto* line = scene()->addPath(path, pen);
    line->setData(kRouteSegment, static_cast<int>(i));
    line->setZValue(2);
    if (direction.length() >= 26) {
      const QPointF mid = direction.center();
      const QPointF delta = (direction.p2() - direction.p1()) / direction.length();
      const QPointF side(-delta.y(), delta.x());
      scene()->addPolygon(QPolygonF{mid + 7 * delta, mid - 4 * delta + 5 * side, mid - 4 * delta - 5 * side},
                          QPen(Qt::white, 1), pen.color())->setZValue(3);
    }
  }
  scene()->setSceneRect(0, 0, last + 46, kTop + (floors - 1) * kFloorHeight + 116);
  if (hasPlayback()) {
    marker_ = scene()->addEllipse(-9, -9, 18, 18, QPen(Qt::white, 2.6), QColor("#142f28"));
    marker_->setZValue(6);
    playback_->setStartValue(0.0);
    playback_->setEndValue(static_cast<qreal>(segments_.size()));
    playback_->setDuration(static_cast<int>(segments_.size()) * 800);
    if (playing) playback_->start();
    else if (same && time > 0) { playback_->start(); playback_->pause(); }
    playback_->setCurrentTime(time);
    placeMarker(playback_->currentValue().toReal());
  }
  fitScene();
  publishPlayback();
}

bool FloorPlanView::isPlaying() const { return playback_->state() == QAbstractAnimation::Running; }

bool FloorPlanView::isPaused() const {
  return playback_->state() == QAbstractAnimation::Paused && playback_->currentTime() > 0;
}

int FloorPlanView::currentStep() const {
  if (!hasPlayback()) return -1;
  return qBound(0, static_cast<int>(playback_->currentValue().toReal() + 0.0001),
                static_cast<int>(segments_.size()));
}

void FloorPlanView::placeMarker(qreal position) {
  if (!marker_ || !hasPlayback()) return;
  const int index = qMin(static_cast<int>(position), static_cast<int>(segments_.size()) - 1);
  marker_->setPos(positionOn(segments_[index].vertices, position - index));
  marker_->setBrush(segments_[index].transfer && position > index && position < index + 1
                        ? kTransfer : QColor("#142f28"));
  marker_->setData(kRouteSegment, currentStep());
}

void FloorPlanView::publishPlayback() {
  const auto step = currentStep();
  Q_EMIT playbackChanged(step, isPlaying(), hasPlayback() && step == segments_.size());
}

void FloorPlanView::togglePlayback() {
  if (!hasPlayback()) return;
  if (isPlaying()) playback_->pause();
  else if (playback_->state() == QAbstractAnimation::Paused && playback_->currentTime() < playback_->duration()) playback_->resume();
  else playback_->start();
  publishPlayback();
}

void FloorPlanView::seekStep(int step) {
  if (!hasPlayback() || step < 0 || step > segments_.size()) return;
  if (playback_->state() == QAbstractAnimation::Stopped) playback_->start();
  playback_->pause();
  playback_->setCurrentTime(800 * step);
  publishPlayback();
}

void FloorPlanView::hideEvent(QHideEvent* event) {
  if (isPlaying()) togglePlayback();
  QGraphicsView::hideEvent(event);
}

void FloorPlanView::fitScene() {
  if (scene()->sceneRect().isEmpty() || viewport()->width() < 10 || viewport()->height() < 10) return;
  resetTransform();
  fitInView(scene()->sceneRect(), Qt::KeepAspectRatio);
  scale(zoom_, zoom_);
}

void FloorPlanView::resizeEvent(QResizeEvent* event) {
  QGraphicsView::resizeEvent(event);
  fitScene();
}

void FloorPlanView::wheelEvent(QWheelEvent* event) {
  if (!(event->modifiers() & Qt::ControlModifier)) { QGraphicsView::wheelEvent(event); return; }
  const qreal next = qBound(1.0, zoom_ * (event->angleDelta().y() > 0 ? 1.18 : 1.0 / 1.18), 3.0);
  scale(next / zoom_, next / zoom_);
  zoom_ = next;
  event->accept();
}

void FloorPlanView::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    for (auto* item : items(event->pos())) {
      while (item && !item->data(kRoomIndex).isValid()) item = item->parentItem();
      if (!item) continue;
      Q_EMIT roomClicked(item->data(kRoomIndex).toInt(), event->modifiers() & Qt::ShiftModifier);
      return;
    }
  }
  QGraphicsView::mousePressEvent(event);
}

}  // namespace qt
