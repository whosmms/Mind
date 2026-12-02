#include "app/MainWindow.h"
#include "commands/SearchReplaceCommands.h"
#include "document/ProjectDocument.h"
#include "features/SearchService.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QVBoxLayout>
namespace lingya
{
namespace
{
class MatchDelegate final : public QStyledItemDelegate
{
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        opt.text.clear();
        auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        QTextDocument doc;
        const auto color =
            opt.palette.color(opt.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText
                                                                         : QPalette::Text);
        doc.setDefaultStyleSheet(QStringLiteral("body{color:%1}").arg(color.name()));
        doc.setDefaultFont(opt.font);
        doc.setHtml(index.data(Qt::UserRole).toString());
        doc.setTextWidth(opt.rect.width() - 8);
        p->save();
        p->setClipRect(opt.rect);
        p->translate(opt.rect.topLeft() + QPoint(4, 2));
        doc.drawContents(p);
        p->restore();
    }
};
} // namespace
void MainWindow::showSearch()
{
    if (m_homeVisible)
        return;
    QDialog dialog(this);
    dialog.setObjectName("projectSearch");
    dialog.setWindowTitle(QStringLiteral("查找和替换"));
    dialog.resize(680, 480);
    auto *column = new QVBoxLayout(&dialog);
    auto *query = new QLineEdit(&dialog);
    query->setObjectName("searchQuery");
    query->setPlaceholderText(QStringLiteral("输入标题、备注或任务名称，搜索整个工程"));
    query->setAccessibleName(QStringLiteral("查找"));
    query->setClearButtonEnabled(true);
    auto *fields = new QFormLayout;
    fields->addRow(QStringLiteral("查找"), query);
    auto *replacement = new QLineEdit(&dialog);
    replacement->setObjectName("searchReplacement");
    replacement->setAccessibleName(QStringLiteral("替换为"));
    replacement->setPlaceholderText(QStringLiteral("替换为（留空可移除查找文字）"));
    replacement->setClearButtonEnabled(true);
    fields->addRow(QStringLiteral("替换为"), replacement);
    column->addLayout(fields);
    auto *scope = new QCheckBox(QStringLiteral("仅当前工作表"), &dialog);
    scope->setObjectName("searchCurrentSheet");
    column->addWidget(scope);
    auto *info = new QLabel(&dialog);
    info->setObjectName("searchResultCount");
    info->setWordWrap(true);
    info->setTextFormat(Qt::PlainText);
    auto *navigation = new QHBoxLayout;
    navigation->addWidget(info, 1);
    auto *previous = new QPushButton(QStringLiteral("上一条"), &dialog);
    auto *next = new QPushButton(QStringLiteral("下一条"), &dialog);
    previous->setObjectName("previousSearchResult");
    next->setObjectName("nextSearchResult");
    previous->setToolTip(QStringLiteral("上一条匹配结果（Shift+F3）"));
    next->setToolTip(QStringLiteral("下一条匹配结果（F3）"));
    previous->setAutoDefault(false);
    next->setAutoDefault(false);
    navigation->addWidget(previous);
    navigation->addWidget(next);
    column->addLayout(navigation);
    auto *list = new QListWidget(&dialog);
    list->setObjectName("searchResults");
    list->setWordWrap(true);
    list->setItemDelegate(new MatchDelegate(list));
    column->addWidget(list, 1);
    auto *row = new QHBoxLayout;
    auto *locate = new QPushButton(QStringLiteral("定位所选"), &dialog),
         *close = new QPushButton(QStringLiteral("关闭"), &dialog);
    locate->setObjectName("locateSearchResult");
    auto *replaceSelected = new QPushButton(QStringLiteral("替换所选"), &dialog);
    replaceSelected->setObjectName("replaceSearchSelection");
    auto *replaceAll = new QPushButton(QStringLiteral("全部替换…"), &dialog);
    replaceAll->setObjectName("replaceAllSearchResults");
    row->addWidget(locate);
    row->addWidget(replaceSelected);
    row->addWidget(replaceAll);
    row->addStretch();
    row->addWidget(close);
    column->addLayout(row);
    SearchService::Results results;
    QObject bindings;
    const auto updateSelection = [&](int index)
    {
        const int count = list->count();
        const bool selected = index >= 0 && index < count;
        locate->setEnabled(selected);
        replaceSelected->setEnabled(selected);
        previous->setEnabled(count > 1);
        next->setEnabled(count > 1);
        if (selected)
        {
            QString position = QStringLiteral("第 %1 / %2 条").arg(index + 1).arg(count);
            if (results.total > count)
                position +=
                    QStringLiteral(" · 共 %1 条，仅显示前 %2 条").arg(results.total).arg(count);
            info->setText(position);
        }
        else
            info->setText(query->text().trimmed().isEmpty()
                              ? QStringLiteral("输入关键词可查找主题、备注和任务。")
                              : QStringLiteral("没有找到匹配内容"));
    };
    const auto refresh = [&]
    {
        results = SearchService::find(m_doc->project(), query->text(), 200,
                                      scope->isChecked() ? m_doc->project().activeSheetId : ID{});
        const QSignalBlocker rebuilding(list);
        list->clear();
        for (const auto &match : results.matches)
        {
            const QString type =
                match.kind == "task"      ? QStringLiteral("任务")
                : match.excerpt.isEmpty() ? QStringLiteral("标题")
                : match.title.contains(query->text().trimmed(), Qt::CaseInsensitive)
                    ? QStringLiteral("标题、备注")
                    : QStringLiteral("备注");
            const QString text = type + QStringLiteral(" · ") + match.context +
                                 QStringLiteral(" · ") + match.title +
                                 (match.excerpt.isEmpty() ? QString{} : "\n" + match.excerpt);
            auto *item = new QListWidgetItem(text, list);
            QString html;
            const auto needle = query->text().trimmed();
            qsizetype from = 0, index;
            while ((index = text.indexOf(needle, from, Qt::CaseInsensitive)) >= 0)
            {
                html += text.mid(from, index - from).toHtmlEscaped() +
                        QStringLiteral("<b style='background:#FFE19B;color:#302213'>") +
                        text.mid(index, needle.size()).toHtmlEscaped() + QStringLiteral("</b>");
                from = index + needle.size();
            }
            item->setData(Qt::UserRole,
                          (html + text.mid(from).toHtmlEscaped()).replace('\n', "<br>"));
            item->setSizeHint(QSize(0, match.excerpt.isEmpty() ? 42 : 66));
        }
        if (list->count())
            list->setCurrentRow(0);
        updateSelection(list->currentRow());
        replaceAll->setEnabled(results.total > 0);
    };
    const auto activate = [&]
    {
        const int index = list->currentRow();
        if (index < 0 || index >= results.matches.size())
            return;
        const auto match = results.matches[index];
        dialog.accept();
        locateIssue(match.sheetId, match.targetId);
    };
    SearchReplaceCommands command(m_commands, m_doc);
    const auto replace = [&](bool all)
    {
        const int index = list->currentRow();
        if (!all && (index < 0 || index >= results.matches.size()))
            return;
        const auto preview = command.preview(
            query->text(), replacement->text(), all ? nullptr : &results.matches[index],
            scope->isChecked() ? m_doc->project().activeSheetId : ID{});
        if (const auto *error = std::get_if<AppError>(&preview))
        {
            info->setText(error->message);
            return;
        }
        const auto &plan = std::get<SearchReplaceCommands::Plan>(preview);
        if (!plan.topics() && !plan.tasks())
        {
            info->setText(QStringLiteral("替换后文字没有变化。"));
            return;
        }
        const QString count =
            QStringLiteral("%1 个主题，%2 个任务").arg(plan.topics()).arg(plan.tasks());
        if (all)
        {
            QMessageBox confirm(QMessageBox::Question, QStringLiteral("确认全部替换"),
                                QStringLiteral("将修改 %1。可以一次撤销这批修改。").arg(count),
                                QMessageBox::NoButton, &dialog);
            confirm.setObjectName("searchReplaceConfirmation");
            confirm.setTextFormat(Qt::PlainText);
            confirm.setDetailedText(plan.examples().join('\n'));
            auto *submit = confirm.addButton(QStringLiteral("全部替换"), QMessageBox::AcceptRole);
            auto *cancel = confirm.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
            confirm.setDefaultButton(cancel);
            confirm.setEscapeButton(cancel);
            confirm.exec();
            if (confirm.clickedButton() != submit)
                return;
        }
        const auto result = command.apply(plan);
        if (const auto *error = std::get_if<AppError>(&result))
            info->setText(error->message);
        else
            info->setText(QStringLiteral("已替换 %1。当前还有 %2 条查找结果。")
                              .arg(count)
                              .arg(results.total));
    };
    connect(scope, &QCheckBox::toggled, &dialog, refresh);
    connect(query, &QLineEdit::textChanged, &dialog, refresh);
    connect(m_doc, &ProjectDocument::changed, &dialog, refresh);
    connect(query, &QLineEdit::returnPressed, &dialog, activate);
    connect(list, &QListWidget::itemActivated, &dialog, activate);
    connect(list, &QListWidget::currentRowChanged, &bindings, updateSelection);
    const auto step = [list](int direction)
    {
        const int count = list->count();
        if (count > 1)
            list->setCurrentRow((list->currentRow() + direction + count) % count);
    };
    connect(previous, &QPushButton::clicked, &bindings, [step] { step(-1); });
    connect(next, &QPushButton::clicked, &bindings, [step] { step(1); });
    auto *findPrevious = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), &dialog);
    auto *findNext = new QShortcut(QKeySequence(Qt::Key_F3), &dialog);
    connect(findPrevious, &QShortcut::activated, previous, &QPushButton::click);
    connect(findNext, &QShortcut::activated, next, &QPushButton::click);
    connect(locate, &QPushButton::clicked, &dialog, activate);
    connect(replaceSelected, &QPushButton::clicked, &dialog, [&] { replace(false); });
    connect(replaceAll, &QPushButton::clicked, &dialog, [&] { replace(true); });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    refresh();
    query->setFocus();
    dialog.exec();
}
} // namespace lingya
