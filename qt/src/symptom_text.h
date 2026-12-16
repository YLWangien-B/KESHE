#pragma once

#include <QStringList>
#include <QVector>

class BipartiteGraph;

namespace qt {

struct SymptomMatches {
  QVector<int> present;
  QStringList excluded;
  QStringList uncertain;
  QStringList unrecognized;
};

SymptomMatches matchSymptomText(const BipartiteGraph& graph, const QString& input);

}  // namespace qt
