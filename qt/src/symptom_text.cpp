#include "symptom_text.h"

#include <QRegularExpression>
#include <QStringView>

#include "ds.h"

namespace qt {
namespace {
struct Alias { const char* name; const char* phrases; };
constexpr Alias kAliases[] = {
    {"发热", "发烧|身体发烫|身上发烫|体温升高"},
    {"咳嗽", "干咳|老咳|一直咳|咳个不停|咳"},
    {"咳痰", "咳出痰|有痰|带痰"},
    {"胸闷", "胸口发闷|胸口闷|胸口憋得慌"},
    {"心悸", "心慌|心跳很快|心跳快|心跳得厉害"},
    {"气短", "喘不上气|上不来气|喘不过气|呼吸不顺|呼吸困难"},
    {"头晕", "头昏|晕乎乎|脑袋发晕"},
    {"头痛", "头疼|头有点疼|脑袋疼|脑壳疼"},
    {"腹痛", "肚子疼|肚子痛|小腹疼|腹部疼"},
    {"腹泻", "拉肚子|拉稀|水样便"},
    {"呕吐", "呕了|吐了|吐过"},
    {"反酸", "冒酸水|泛酸|酸水往上涌"},
    {"腰痛", "腰疼|腰部疼"},
    {"关节痛", "关节疼|膝关节疼"},
    {"皮疹", "起疹子|长疹子|起红疹"},
    {"瘙痒", "皮肤痒|身上痒|发痒"},
    {"尿频", "小便次数多|老想小便|总想尿"},
    {"尿痛", "尿尿疼|小便疼|排尿疼"},
    {"耳鸣", "耳朵嗡嗡响|耳朵响"},
    {"鼻塞", "鼻子堵|鼻子不通气|鼻子不通"},
    {"咽痛", "嗓子疼|嗓子也疼|嗓子有点疼|嗓子痛|喉咙痛|喉咙疼"},
    {"视力下降", "看东西模糊|视物模糊|看东西变模糊"},
    {"眼红", "眼睛发红|眼睛红|眼睛红了"},
    {"乏力", "没力气|浑身无力|浑身没劲|四肢无力"},
    {"失眠", "睡不着|入睡困难"},
};
struct Word { int symptom; QString text; };
enum Evidence { Present = 1, Excluded = 2, Uncertain = 4 };

void appendUnique(QStringList& lines, const QString& text) {
  if (!text.isEmpty() && !lines.contains(text)) lines.append(text);
}
}  // namespace

SymptomMatches matchSymptomText(const BipartiteGraph& graph, const QString& input) {
  QVector<Word> words;
  for (int i = 0; i < graph.symptomCount(); ++i)
    words.append({i, QString::fromUtf8(graph.symptomName(i))});
  for (const auto& alias : kAliases) {
    const int id = graph.findSymptom(alias.name);
    if (id < 0) continue;
    for (const auto& phrase : QString::fromUtf8(alias.phrases).split(QLatin1Char('|')))
      words.append({id, phrase});
  }

  // 分句处理。顿号和「和」保留在同一分句，让否定覆盖并列词。
  static const QRegularExpression clauseBreak(QStringLiteral(
      "[，,。！？!?；;\\n]+|但是|不过|但|只是|就是|另外|同时|还有|也有"));
  static const QRegularExpression unclear(QStringLiteral(
      "不确定|不清楚|不能确定|有没有|会不会|说不准|好像|可能|疑似|是否|是不是|不太|不是不|并非没有"));
  static const QRegularExpression negation(QStringLiteral(
      "(?:没有|并没有|没|未见|未|并无|无|不是|不)(?:明显|感觉到|感到|出现|持续|怎么|特别|再|在)*[\\s和与及、]*(?:[一二三四五六七0-9]+[天周月小时])?\\s*$"));
  static const QRegularExpression absentAfter(QStringLiteral("^\\s*(?:也|都|并)?(?:没有|没见|未见|未出现)\\s*$"));
  static const QRegularExpression conjunction(QStringLiteral("^[\\s、和与及或也都]*$"));
  static const QRegularExpression timeTail(QStringLiteral("^[了几两一二三四五六七0-9天周月小时多\\s]+$"));
  SymptomMatches result;
  QVector<int> seenOrder;
  int evidence[BipartiteGraph::kMaxSymptoms]{};
  const auto normalized = input.normalized(QString::NormalizationForm_KC);
  for (const auto& raw : normalized.split(clauseBreak, Qt::SkipEmptyParts)) {
    const auto clause = raw.trimmed();
    if (clause.isEmpty()) continue;
    const bool uncertain = clause.contains(unclear);
    int context = Present;
    qsizetype end = 0;
    bool any = false;
    for (qsizetype pos = 0; pos < clause.size();) {
      const Word* longest = nullptr;
      for (const auto& word : words) {
        if (longest && longest->text.size() >= word.text.size()) continue;
        if (QStringView(clause).mid(pos).startsWith(word.text)) longest = &word;
      }
      if (!longest) { ++pos; continue; }
      const auto prefix = clause.mid(end, pos - end);
      if (uncertain) context = Uncertain;
      else if (prefix.contains(negation)) context = Excluded;
      else if (!any || !conjunction.match(prefix).hasMatch()) context = Present;
      const int id = longest->symptom;
      if (!evidence[id]) seenOrder.append(id);
      pos += longest->text.size();
      const auto suffix = clause.mid(pos);
      evidence[id] |= !uncertain && absentAfter.match(suffix).hasMatch() ? Excluded : context;
      end = pos;
      any = true;
    }
    if (!any && !clause.trimmed().isEmpty()) appendUnique(result.unrecognized, clause);
    if (any) {
      const auto tail = clause.mid(end).trimmed();
      // 保留独立的未识别词，例如「发热 其他词」。短句中的时间量词无需反复提示。
      if (end < clause.size() && clause[end].isSpace() &&
          !tail.isEmpty() && !tail.contains(timeTail))
        appendUnique(result.unrecognized, tail);
    }
  }
  for (int id : seenOrder) {
    const auto name = QString::fromUtf8(graph.symptomName(id));
    switch (evidence[id]) {
      case Present: result.present.append(id); break;
      case Excluded: result.excluded.append(name); break;
      default: result.uncertain.append(name); break;
    }
  }
  return result;
}

}  // namespace qt
