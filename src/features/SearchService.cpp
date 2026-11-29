#include "features/SearchService.h"
#include <algorithm>
namespace lingya::SearchService
{
bool taskInScope(const Project &project, const Task &task, const ID &scope)
{
    if (scope.isEmpty())
        return true;
    for (const auto &sheet : project.sheets)
        if (const auto *gantt = std::get_if<GanttSheet>(&sheet); gantt && gantt->id == scope)
            return task.source ? (!gantt->filter.sourceSheetId ||
                                  task.source->sheetId == *gantt->filter.sourceSheetId)
                               : gantt->filter.includeStandalone;
    return task.source && task.source->sheetId == scope;
}

Results find(const Project &project, const QString &input, int limit, const ID &sheetScope)
{
    Results result;
    const QString query = input.trimmed();
    if (query.isEmpty() || limit <= 0)
        return result;
    const auto add = [&](const ID &sheetId, const BaseNode &node, const QString &context)
    {
        if (!sheetScope.isEmpty() && sheetScope != sheetId)
            return;
        const bool titleMatch = node.title.contains(query, Qt::CaseInsensitive);
        const int noteIndex = node.note.indexOf(query, 0, Qt::CaseInsensitive);
        if (!titleMatch && noteIndex < 0)
            return;
        ++result.total;
        if (result.matches.size() >= limit)
            return;
        const QString excerpt =
            noteIndex < 0 ? QString()
                          : node.note.mid(qMax(0, noteIndex - 20), 140).replace('\n', " ");
        result.matches.append({sheetId, node.id, "node", node.title, context, excerpt});
    };
    for (const auto &sheet : project.sheets)
    {
        if (const auto *tree = std::get_if<TreeSheet>(&sheet))
            for (const auto &node : tree->nodes)
                add(tree->id, node, tree->name);
        else if (const auto *flow = std::get_if<FlowSheet>(&sheet))
            for (const auto &node : flow->nodes)
                add(flow->id, node, flow->name);
    }
    for (const auto &task : project.tasks)
        if (taskInScope(project, task, sheetScope) &&
            task.title.contains(query, Qt::CaseInsensitive))
        {
            ++result.total;
            if (result.matches.size() < limit)
                result.matches.append(
                    {{}, task.id, "task", task.title, QStringLiteral("任务"), {}});
        }
    // 同表同名的命中保留各自的位置，避免用户在替换所选时只能猜测对象。
    QMap<QPair<ID, QString>, int> counts;
    for (const auto &match : result.matches)
        ++counts[{match.sheetId, match.title}];
    QMap<QPair<ID, QString>, int> ordinal;
    for (auto &match : result.matches)
    {
        const auto key = qMakePair(match.sheetId, match.title);
        if (counts.value(key) < 2)
            continue;
        const int number = ++ordinal[key];
        if (match.kind == "task")
        {
            match.context = QStringLiteral("同名任务 %1").arg(number);
            continue;
        }
        for (const auto &sheet : project.sheets)
        {
            if (const auto *tree = std::get_if<TreeSheet>(&sheet);
                tree && tree->id == match.sheetId)
            {
                QStringList path;
                auto it = tree->nodes.constFind(match.targetId);
                while (it != tree->nodes.cend() && it->parentId && path.size() < tree->nodes.size())
                {
                    path.prepend(QString::number(it->order + 1));
                    it = tree->nodes.constFind(*it->parentId);
                }
                match.context += path.isEmpty() ? QStringLiteral(" › 根主题")
                                                : QStringLiteral(" › 分支 %1").arg(path.join('.'));
                break;
            }
            if (const auto *flow = std::get_if<FlowSheet>(&sheet);
                flow && flow->id == match.sheetId)
            {
                const auto at = flow->nodes.value(match.targetId).position;
                match.context += QStringLiteral(" › 同名节点 %1 (%2, %3)")
                                     .arg(number)
                                     .arg(qRound(at.x()))
                                     .arg(qRound(at.y()));
                break;
            }
        }
    }
    return result;
}
} // namespace lingya::SearchService
