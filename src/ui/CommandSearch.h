#pragma once

#include <QAction>
#include <QDialog>
#include <QHeaderView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace lingya
{
struct SearchableCommand
{
    QPointer<QAction> action;
    QString location;
    QString alias;
};

// 删掉菜单助记符，保留诸如「任务属性」这样的实际名称。
inline QString commandCaption(QString label)
{
    static const QRegularExpression mnemonic(QStringLiteral("\\(&[A-Za-z0-9]\\)"));
    return label.remove(mnemonic).remove('&').trimmed();
}

class CommandSearch final : public QDialog
{
  public:
    CommandSearch(QList<SearchableCommand> commands, const QKeySequence &shortcut, QWidget *parent)
        : QDialog(parent), m_commands(std::move(commands))
    {
        setObjectName("commandSearchDialog");
        setWindowTitle(QStringLiteral("查找命令"));
        resize(qMin(640, parent->width()), qMin(430, parent->height()));
        auto *layout = new QVBoxLayout(this);
        m_query = new QLineEdit(this);
        m_query->setObjectName("commandSearchInput");
        m_query->setAccessibleName(QStringLiteral("搜索命令"));
        m_query->setPlaceholderText(QStringLiteral("输入命令名称、所在位置或快捷键"));
        m_query->setClearButtonEnabled(true);
        m_query->installEventFilter(this);
        auto *searchBar = new QHBoxLayout;
        searchBar->addWidget(m_query, 1);
        if (!shortcut.isEmpty())
        {
            auto *key = new QLabel(shortcut.toString(QKeySequence::NativeText), this);
            key->setObjectName("commandSearchShortcut");
            key->setAccessibleName(QStringLiteral("打开查找命令的快捷键"));
            key->setProperty("secondary", true);
            searchBar->addWidget(key);
        }
        layout->addLayout(searchBar);
        m_list = new QTreeWidget(this);
        m_list->setObjectName("commandSearchResults");
        m_list->setAccessibleName(QStringLiteral("可用命令"));
        m_list->setHeaderLabels(
            {QStringLiteral("命令"), QStringLiteral("所在位置"), QStringLiteral("快捷键")});
        m_list->setRootIsDecorated(false);
        m_list->setUniformRowHeights(true);
        m_list->header()->setStretchLastSection(false);
        m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        layout->addWidget(m_list, 1);
        m_empty = new QLabel(QStringLiteral("当前没有匹配的可用命令"), this);
        m_empty->setObjectName("commandSearchEmpty");
        m_empty->setAlignment(Qt::AlignCenter);
        layout->addWidget(m_empty, 1);
        connect(m_query, &QLineEdit::textChanged, this, &CommandSearch::refresh);
        connect(m_query, &QLineEdit::returnPressed, this,
                [this]
                {
                    if (!m_composing)
                        choose(m_list->currentItem());
                });
        connect(m_list, &QTreeWidget::itemActivated, this, &CommandSearch::choose);
        connect(m_list, &QTreeWidget::itemClicked, this, &CommandSearch::choose);
        m_list->ensurePolished();
        refresh();
        m_query->setFocus();
    }

    QPointer<QAction> selected() const
    {
        return m_selected;
    }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == m_query && event->type() == QEvent::InputMethod)
            m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        if (object == m_query && event->type() == QEvent::KeyPress && !m_composing)
        {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (key->modifiers() == Qt::NoModifier && m_list->topLevelItemCount() &&
                (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up))
            {
                const int row = m_list->indexOfTopLevelItem(m_list->currentItem());
                const int next = qBound(0, row + (key->key() == Qt::Key_Down ? 1 : -1),
                                        m_list->topLevelItemCount() - 1);
                m_list->setCurrentItem(m_list->topLevelItem(next));
                return true;
            }
        }
        return QDialog::eventFilter(object, event);
    }

  private:
    void refresh()
    {
        const auto words = m_query->text().simplified().split(' ', Qt::SkipEmptyParts);
        m_list->clear();
        for (int index = 0; index < m_commands.size(); ++index)
        {
            const auto &entry = m_commands[index];
            if (!entry.action || !entry.action->isEnabled() || !entry.action->isVisible())
                continue;
            const auto title = commandCaption(entry.action->text());
            QStringList keys;
            for (const auto &key : entry.action->shortcuts())
                keys.append(key.toString(QKeySequence::NativeText));
            const auto shortcuts = keys.join(QStringLiteral(" / "));
            const auto searchable =
                title + ' ' + entry.alias + ' ' + entry.location + ' ' + shortcuts;
            if (!std::all_of(words.cbegin(), words.cend(), [&](const QString &word)
                             { return searchable.contains(word, Qt::CaseInsensitive); }))
                continue;
            auto *row = new QTreeWidgetItem(m_list, {title, entry.location, shortcuts});
            row->setData(0, Qt::UserRole, index);
            row->setIcon(0, resultIcon(entry.action->icon()));
        }
        auto *first = m_list->topLevelItem(0);
        m_list->setVisible(first != nullptr);
        m_empty->setVisible(first == nullptr);
        if (first)
            m_list->setCurrentItem(first);
    }

    QIcon resultIcon(const QIcon &source) const
    {
        const auto colors = m_list->palette();
        if (source.isNull() || colors.base().color().lightness() >= 128)
            return source;
        // 深色底上沿用列表文字色画命令符号，保留原图形与高分屏缩放比例。
        auto image = source.pixmap(QSize(18, 18), m_list->devicePixelRatioF());
        if (image.isNull())
            return source;
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), colors.text().color());
        painter.end();
        QIcon icon(image);
        icon.addPixmap(image, QIcon::Selected);
        return icon;
    }

    void choose(QTreeWidgetItem *row)
    {
        if (!row)
            return;
        m_selected = m_commands.at(row->data(0, Qt::UserRole).toInt()).action;
        if (m_selected && m_selected->isEnabled() && m_selected->isVisible())
            accept();
        else
            refresh();
    }

    QList<SearchableCommand> m_commands;
    QPointer<QAction> m_selected;
    QLineEdit *m_query;
    QTreeWidget *m_list;
    QLabel *m_empty;
    bool m_composing = false;
};
} // namespace lingya
