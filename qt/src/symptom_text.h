#pragma once

#include <QStringList>
#include <QVector>

class BipartiteGraph;

namespace qt {

struct SymptomMatches {
  QVector<int> present;
  QVector<int> excluded;
  QVector<int> uncertain;
  QStringList unrecognized;
};

SymptomMatches matchSymptomText(const BipartiteGraph& graph, const QString& input);

}  // namespace qt
