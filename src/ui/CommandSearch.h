#pragma once

#include <QAction>
#include <QApplication>
#include <QFocusEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <utility>

namespace lingya
{
struct SearchableCommand
{
    QPointer<QAction> action;
    QString location;
    QString alias;
};

inline QString commandCaption(QString label)
{
    static const QRegularExpression mnemonic(QStringLiteral("\\(&[A-Za-z0-9]\\)"));
    return label.remove(mnemonic).remove('&').trimmed();
}

// 命令名称独占首行，位置与快捷键在下一行。两行分别量取，不抢同一行的宽度。
class CommandResultDelegate final : public QStyledItemDelegate
{
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QFontMetrics detail(detailFont(option.font));
        const int width = qMax(option.fontMetrics.horizontalAdvance(index.data().toString()),
                               detail.horizontalAdvance(index.data(Qt::StatusTipRole).toString()));
        return {width + 58, option.fontMetrics.height() + detail.height() + 14};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem background(option);
        initStyleOption(&background, index);
        const QString title = background.text;
        const QIcon icon = background.icon;
        background.text.clear();
        background.icon = {};
        const auto *style = option.widget ? option.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter, option.widget);
        painter->save();
        const QRect row = option.rect.adjusted(12, 4, -12, -4);
        painter->setClipRect(row);
        icon.paint(painter, QRect(row.left(), row.center().y() - 9, 18, 18));
        const QRect copy = row.adjusted(30, 0, 0, 0);
        const QFont small = detailFont(option.font);
        const int h = option.fontMetrics.height();
        const int sh = QFontMetrics(small).height();
        const int top = copy.top() + (copy.height() - h - sh - 2) / 2;
        const QColor ink = background.palette.color(QPalette::Text);
        painter->setFont(option.font);
        painter->setPen(ink);
        painter->drawText(QRect(copy.left(), top, copy.width(), h),
                          Qt::AlignLeft | Qt::AlignVCenter, title);
        QColor secondary = ink;
        secondary.setAlpha(190);
        painter->setPen(secondary);
        painter->setFont(small);
        painter->drawText(QRect(copy.left(), top + h + 2, copy.width(), sh),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(Qt::StatusTipRole).toString());
        painter->restore();
    }

  private:
    static QFont detailFont(QFont font)
    {
        if (font.pixelSize() > 0)
            font.setPixelSize(qMax(11, font.pixelSize() - 2));
        else
            font.setPointSizeF(qMax(8.0, font.pointSizeF() - 1));
        return font;
    }
};

class CommandSearch final : public QWidget
{
  public:
    using Commands = std::function<QList<SearchableCommand>()>;
    CommandSearch(QMenuBar *bar, QAction *file, QWidget *account, QAction *find,
                  const QList<QToolButton *> &quick, Commands commands)
        : QWidget(bar), m_bar(bar), m_file(file), m_account(account), m_host(bar->window()),
          m_quick(quick), m_commands(std::move(commands))
    {
        setObjectName("topCommandBar");
        setAccessibleName(QStringLiteral("常用命令"));
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(1, 0, 1, 0);
        row->setSpacing(4);
        for (auto *button : quick)
        {
            button->setProperty("topQuick", true);
            button->setCursor(Qt::PointingHandCursor);
            row->addWidget(button, 0, Qt::AlignVCenter);
        }
        row->addStretch();
        m_query = new QLineEdit(this);
        m_query->setObjectName("commandSearchInput");
        m_query->setPlaceholderText(QStringLiteral("查找命令"));
        m_query->setAccessibleName(QStringLiteral("查找命令"));
        m_query->setClearButtonEnabled(true);
        m_query->addAction(find, QLineEdit::LeadingPosition);
        row->addWidget(m_query, 0, Qt::AlignVCenter);

        // 结果层属于主窗口，覆盖功能区但不改变工作区尺寸，也不接管原生菜单的键盘焦点。
        m_panel = new QFrame(m_host);
        m_panel->setObjectName("commandResultsPanel");
        m_panel->setAccessibleName(QStringLiteral("命令搜索结果"));
        auto *column = new QVBoxLayout(m_panel);
        column->setContentsMargins(5, 5, 5, 5);
        m_list = new QListWidget(m_panel);
        m_list->setObjectName("commandSearchResults");
        m_list->setAccessibleName(QStringLiteral("可用命令"));
        m_list->setFrameShape(QFrame::NoFrame);
        m_list->setTextElideMode(Qt::ElideNone);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setFocusPolicy(Qt::NoFocus);
        m_list->setMouseTracking(true);
        m_list->setCursor(Qt::PointingHandCursor);
        m_list->setItemDelegate(new CommandResultDelegate(m_list));
        m_list->setUniformItemSizes(true);
        column->addWidget(m_list);
        m_empty = new QLabel(QStringLiteral("没有匹配的命令"), m_panel);
        m_empty->setObjectName("commandSearchEmpty");
        m_empty->setAlignment(Qt::AlignCenter);
        column->addWidget(m_empty);
        m_panel->hide();

        m_refresh.setSingleShot(true);
        connect(&m_refresh, &QTimer::timeout, this,
                [this]
                {
                    if (isOpen())
                        refresh(false);
                });
        connect(m_query, &QLineEdit::textChanged, this,
                [this]
                {
                    if (isOpen())
                        refresh(true);
                });
        connect(m_query, &QLineEdit::returnPressed, this,
                [this]
                {
                    if (isOpen() && !m_composing)
                        choose(m_list->currentItem());
                });
        connect(m_list, &QListWidget::itemClicked, this, &CommandSearch::choose);
        connect(find, &QAction::triggered, this,
                [this]
                {
                    m_query->setFocus(Qt::ShortcutFocusReason);
                    m_query->selectAll();
                    open();
                });
        const auto updateHint = [this, find]
        {
            auto hint = QStringLiteral("按名称、位置或快捷键查找");
            if (!find->shortcut().isEmpty())
                hint += QStringLiteral(" · ") + find->shortcut().toString(QKeySequence::NativeText);
            m_query->setToolTip(hint);
            m_query->setAccessibleDescription(hint);
        };
        connect(find, &QAction::changed, this, updateHint);
        updateHint();
        connect(qApp, &QApplication::focusChanged, this,
                [this](QWidget *before, QWidget *after)
                {
                    if (after == m_query && before && before->window() == m_host &&
                        before != m_bar && !inSearch(before))
                        m_previousFocus = before;
                    if (isOpen() && after && !inSearch(after))
                        dismiss(false);
                });
        qApp->installEventFilter(this);
        placeInMenuBar();
    }

    ~CommandSearch() override
    {
        qApp->removeEventFilter(this);
        disconnect(qApp, nullptr, this, nullptr);
        delete m_panel.data();
    }

    void requestRefresh()
    {
        if (isOpen() && !m_refresh.isActive())
            m_refresh.start(0);
    }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        const auto type = event->type();
        if ((object == m_bar || object == m_account) &&
            (type == QEvent::Resize || type == QEvent::Move || type == QEvent::LayoutRequest ||
             type == QEvent::Show || type == QEvent::FontChange || type == QEvent::StyleChange))
            placeInMenuBar();
        if (object == m_host && (type == QEvent::WindowDeactivate || type == QEvent::Hide))
            dismiss(false);
        if (isOpen() &&
            (type == QEvent::ActionAdded || type == QEvent::ActionRemoved ||
             type == QEvent::ActionChanged) &&
            qobject_cast<QMenu *>(object) && m_host->isAncestorOf(static_cast<QMenu *>(object)))
            requestRefresh();
        if (isOpen() && object == m_list &&
            (type == QEvent::PaletteChange || type == QEvent::FontChange))
            requestRefresh();
        if (type == QEvent::MouseButtonPress)
        {
            if (object == m_query)
                open();
            else if (isOpen())
                if (auto *widget = qobject_cast<QWidget *>(object); widget && !inSearch(widget))
                    dismiss(false);
        }
        if (object != m_query)
            return false;
        if (type == QEvent::FocusIn)
        {
            auto reason = static_cast<QFocusEvent *>(event)->reason();
            if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason)
                open();
        }
        if (type == QEvent::InputMethod)
            m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        if (type == QEvent::FocusOut)
            m_composing = false;
        if (type == QEvent::KeyPress && !m_composing)
        {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape && isOpen())
            {
                dismiss(true);
                return true;
            }
            if (key->modifiers() == Qt::NoModifier &&
                (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up))
            {
                if (!isOpen())
                    open();
                else if (m_list->count())
                    m_list->setCurrentRow(
                        qBound(0, m_list->currentRow() + (key->key() == Qt::Key_Down ? 1 : -1),
                               m_list->count() - 1));
                return true;
            }
            if (!isOpen() && !key->text().isEmpty() && key->text().front().isPrint())
                open();
        }
        return false;
    }

  private:
    bool isOpen() const
    {
        return m_panel && !m_panel->isHidden();
    }
    bool inSearch(QWidget *widget) const
    {
        return widget == m_query || m_query->isAncestorOf(widget) ||
               (m_panel && (widget == m_panel || m_panel->isAncestorOf(widget)));
    }

    void placeInMenuBar()
    {
        if (!m_file || !m_account)
            return;
        const int left = m_bar->actionGeometry(m_file).right() + 9;
        const int right = qMin(m_bar->width(), m_account->geometry().left()) - 9;
        const int width = qMax(0, right - left);
        const int searchWidth = qBound(114, width / 3, 234);
        int quickWidth = 12;
        for (auto *button : m_quick)
            quickWidth += button->fontMetrics().horizontalAdvance(button->text()) +
                          button->iconSize().width() + 32;
        for (auto *button : m_quick)
            button->setToolButtonStyle(width >= quickWidth + searchWidth
                                           ? Qt::ToolButtonTextBesideIcon
                                           : Qt::ToolButtonIconOnly);
        m_query->setFixedWidth(searchWidth);
        m_bar->setMinimumHeight(qMax(44, m_query->sizeHint().height() + 8));
        setGeometry(left, 2, width, qMax(0, m_bar->height() - 5));
        if (isOpen())
            positionPanel();
    }

    void positionPanel()
    {
        const auto anchor = m_query->mapTo(m_host, QPoint(m_query->width(), m_query->height() + 5));
        const int availableWidth = qMax(1, m_host->width() - 16);
        const int width = qMin(availableWidth, qMax(404, m_list->sizeHintForColumn(0) + 38));
        const int items = m_list->count();
        const int height = items ? qMin(items, 6) * m_list->sizeHintForRow(0) + 12 : 58;
        m_panel->setGeometry(qBound(8, anchor.x() - width, qMax(8, m_host->width() - width - 8)),
                             anchor.y(), width,
                             qMax(1, qMin(height, m_host->height() - anchor.y() - 8)));
    }

    void open()
    {
        if (!isVisible() || !m_panel)
            return;
        m_panel->show();
        refresh(true);
        m_panel->raise();
    }

    QIcon resultIcon(const QIcon &source) const
    {
        const auto colors = m_list->palette();
        if (source.isNull() || colors.base().color().lightness() >= 128)
            return source;
        auto image = source.pixmap(QSize(18, 18), m_list->devicePixelRatioF());
        if (image.isNull())
            return source;
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), colors.text().color());
        painter.end();
        return QIcon(image);
    }

    void refresh(bool reset)
    {
        const auto selected = m_results.value(m_list->currentRow());
        const int offset = reset ? 0 : m_list->verticalScrollBar()->value();
        const auto words = m_query->text().simplified().split(' ', Qt::SkipEmptyParts);
        m_list->clear();
        m_results.clear();
        for (const auto &entry : m_commands())
        {
            if (!entry.action)
                continue;
            const auto title = commandCaption(entry.action->text());
            QStringList keys;
            for (const auto &key : entry.action->shortcuts())
                keys.append(key.toString(QKeySequence::NativeText));
            QString detail = entry.location;
            if (!keys.isEmpty())
                detail += QStringLiteral("   ·   ") + keys.join(QStringLiteral(" / "));
            const auto searchable = title + ' ' + entry.alias + ' ' + detail;
            if (!std::all_of(words.cbegin(), words.cend(), [&](const auto &word)
                             { return searchable.contains(word, Qt::CaseInsensitive); }))
                continue;
            auto *item = new QListWidgetItem(resultIcon(entry.action->icon()), title, m_list);
            item->setData(Qt::StatusTipRole, detail);
            item->setToolTip(title + QStringLiteral(" · ") + detail);
            item->setData(Qt::AccessibleDescriptionRole, detail);
            m_results.append(entry.action);
        }
        const bool empty = m_results.isEmpty();
        m_list->setVisible(!empty);
        m_empty->setVisible(empty);
        if (!empty)
            m_list->setCurrentRow(reset ? 0 : qMax(0, m_results.indexOf(selected)));
        positionPanel();
        m_list->verticalScrollBar()->setValue(offset);
    }

    void dismiss(bool restoreFocus)
    {
        if (!isOpen())
            return;
        m_panel->hide();
        m_query->clear();
        if (restoreFocus && m_previousFocus && m_previousFocus->isVisible() &&
            m_previousFocus->isEnabled())
            m_previousFocus->setFocus();
        else if (restoreFocus)
            m_host->setFocus();
    }

    void choose(QListWidgetItem *item)
    {
        const auto action = m_results.value(m_list->row(item));
        const auto available = m_commands();
        if (!action || std::none_of(available.cbegin(), available.cend(),
                                    [&](const auto &entry) { return entry.action == action; }))
        {
            refresh(false);
            return;
        }
        dismiss(true);
        if (action && action->isEnabled() && action->isVisible())
            action->trigger();
    }

    QMenuBar *m_bar;
    QPointer<QAction> m_file;
    QPointer<QWidget> m_account;
    QWidget *m_host;
    QList<QToolButton *> m_quick;
    Commands m_commands;
    QLineEdit *m_query;
    QPointer<QFrame> m_panel;
    QListWidget *m_list;
    QLabel *m_empty;
    QTimer m_refresh;
    QList<QPointer<QAction>> m_results;
    QPointer<QWidget> m_previousFocus;
    bool m_composing = false;
};
} // namespace lingya
