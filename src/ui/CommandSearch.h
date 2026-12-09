#pragma once

#include <QAction>
#include <QApplication>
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
#include <QTimer>
#include <QToolButton>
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

// 菜单栏保留原生文件菜单和右上角账号，命令行使用二者之间的可用空间。
class CommandSearch final : public QWidget
{
  public:
    using Commands = std::function<QList<SearchableCommand>()>;
    CommandSearch(QMenuBar *bar, QAction *file, QWidget *account, QAction *find, Commands commands)
        : QWidget(bar), m_bar(bar), m_file(file), m_account(account),
          m_commands(std::move(commands))
    {
        setObjectName("topCommandBar");
        setAccessibleName(QStringLiteral("顶栏命令"));
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(3);
        m_query = new QLineEdit(this);
        m_query->setObjectName("commandSearchInput");
        m_query->setPlaceholderText(QStringLiteral("查找命令"));
        m_query->setAccessibleName(QStringLiteral("查找命令"));
        m_query->setClearButtonEnabled(true);
        m_query->addAction(find, QLineEdit::LeadingPosition);
        layout->addWidget(m_query);
        m_list = new QListWidget(this);
        m_list->setObjectName("commandSearchResults");
        m_list->setAccessibleName(QStringLiteral("可用命令"));
        m_list->setFlow(QListView::LeftToRight);
        m_list->setWrapping(false);
        m_list->setMovement(QListView::Static);
        m_list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setFrameShape(QFrame::NoFrame);
        m_list->setIconSize(QSize(16, 16));
        m_list->setCursor(Qt::PointingHandCursor);
        m_list->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        layout->addWidget(m_list, 1);
        m_empty = new QLabel(QStringLiteral("没有匹配的命令"), this);
        m_empty->setObjectName("commandSearchEmpty");
        m_empty->setProperty("secondary", true);
        layout->addWidget(m_empty, 1);
        m_empty->hide();
        auto *scroll = m_list->horizontalScrollBar();
        const auto pageButton = [&](bool forward)
        {
            auto *button = new QToolButton(this);
            button->setObjectName(forward ? "nextCommands" : "previousCommands");
            button->setAccessibleName(forward ? QStringLiteral("下一组命令")
                                              : QStringLiteral("上一组命令"));
            button->setToolTip(button->accessibleName());
            button->setText(forward ? QStringLiteral("›") : QStringLiteral("‹"));
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setCursor(Qt::PointingHandCursor);
            auto policy = button->sizePolicy();
            policy.setRetainSizeWhenHidden(true);
            button->setSizePolicy(policy);
            layout->addWidget(button);
            connect(button, &QToolButton::clicked, scroll,
                    [scroll, forward]
                    {
                        scroll->triggerAction(forward ? QAbstractSlider::SliderPageStepAdd
                                                      : QAbstractSlider::SliderPageStepSub);
                    });
            return button;
        };
        m_back = pageButton(false);
        m_next = pageButton(true);
        connect(scroll, &QScrollBar::rangeChanged, this, &CommandSearch::updatePaging);
        connect(scroll, &QScrollBar::valueChanged, this, &CommandSearch::updatePaging);
        updatePaging();

        m_refresh.setSingleShot(true);
        connect(&m_refresh, &QTimer::timeout, this, [this] { refresh(false); });
        connect(m_query, &QLineEdit::textChanged, this, [this] { refresh(true); });
        connect(m_query, &QLineEdit::returnPressed, this,
                [this]
                {
                    if (!m_composing)
                        choose(m_list->currentItem());
                });
        connect(m_list, &QListWidget::itemClicked, this, &CommandSearch::choose);
        connect(find, &QAction::triggered, this,
                [this]
                {
                    refresh(true);
                    m_query->setFocus(Qt::ShortcutFocusReason);
                    m_query->selectAll();
                    if (m_list->count())
                        m_list->setCurrentRow(0);
                });
        const auto updateHint = [this, find]
        {
            auto hint = QStringLiteral("按命令名称、所在位置或快捷键查找");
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
                    if (after && isAncestorOf(after) && before && before->window() == window() &&
                        !isAncestorOf(before) && before != m_bar)
                        m_previousFocus = before;
                });
        m_query->installEventFilter(this);
        m_list->installEventFilter(this);
        m_bar->installEventFilter(this);
        m_account->installEventFilter(this);
        placeInMenuBar();
        requestRefresh();
    }

    void requestRefresh()
    {
        if (!m_refresh.isActive())
            m_refresh.start(0);
    }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        const auto type = event->type();
        if ((object == m_bar || object == m_account) &&
            (type == QEvent::Resize || type == QEvent::Move || type == QEvent::LayoutRequest ||
             type == QEvent::Show || type == QEvent::StyleChange || type == QEvent::FontChange))
            placeInMenuBar();
        if (qobject_cast<QMenu *>(object) &&
            (type == QEvent::ActionAdded || type == QEvent::ActionRemoved ||
             type == QEvent::ActionChanged))
            requestRefresh();
        if (object == m_list && (type == QEvent::PaletteChange || type == QEvent::StyleChange ||
                                 type == QEvent::DevicePixelRatioChange))
            requestRefresh();
        if (object == m_query && type == QEvent::InputMethod)
            m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        if (object == m_query && type == QEvent::FocusOut)
            m_composing = false;
        if ((object == m_query || object == m_list) && type == QEvent::KeyPress && !m_composing)
        {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (key->modifiers() == Qt::NoModifier)
            {
                if (key->key() == Qt::Key_Escape)
                {
                    finishSearch();
                    return true;
                }
                if (object == m_query && m_list->count() &&
                    (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up))
                {
                    m_list->setCurrentRow(
                        qBound(0, m_list->currentRow() + (key->key() == Qt::Key_Down ? 1 : -1),
                               m_list->count() - 1));
                    m_list->scrollToItem(m_list->currentItem());
                    return true;
                }
                if (object == m_list &&
                    (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter ||
                     key->key() == Qt::Key_Space))
                {
                    choose(m_list->currentItem());
                    return true;
                }
            }
        }
        return QWidget::eventFilter(object, event);
    }

  private:
    void updatePaging()
    {
        const auto *scroll = m_list->horizontalScrollBar();
        const bool overflow = scroll->maximum() > scroll->minimum() && !m_list->isHidden();
        m_back->setVisible(overflow);
        m_next->setVisible(overflow);
        m_back->setEnabled(scroll->value() > scroll->minimum());
        m_next->setEnabled(scroll->value() < scroll->maximum());
    }

    void placeInMenuBar()
    {
        // QMenuBar 不提供中间控件的布局槽。按当前主题实测的菜单边界排布，避免挤占登录入口。
        if (!m_file || !m_account)
            return;
        const int left = m_bar->actionGeometry(m_file).right() + 8;
        const int right = qMin(m_bar->width(), m_account->geometry().left()) - 8;
        const int width = qMax(0, right - left);
        m_query->setFixedWidth(qBound(90, width / 4, 144));
        m_bar->setMinimumHeight(
            qMax(m_query->sizeHint().height(), m_list->fontMetrics().height() + 14) + 6);
        setGeometry(left, 2, width, qMax(0, m_bar->height() - 5));
    }

    QIcon resultIcon(const QIcon &source) const
    {
        const auto colors = m_list->palette();
        if (source.isNull() || colors.base().color().lightness() >= 128)
            return source;
        auto image = source.pixmap(m_list->iconSize(), m_list->devicePixelRatioF());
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

    void refresh(bool resetPosition)
    {
        auto *scroll = m_list->horizontalScrollBar();
        const int offset = resetPosition ? 0 : scroll->value();
        const auto selected = m_results.value(m_list->currentRow());
        const auto words = m_query->text().simplified().split(' ', Qt::SkipEmptyParts);
        QList<QPointer<QAction>> results;
        const auto paletteKey = m_list->palette().cacheKey();
        const auto pixelRatio = m_list->devicePixelRatioF();
        for (const auto &entry : m_commands())
        {
            if (!entry.action)
                continue;
            const auto title = commandCaption(entry.action->text());
            QStringList keys;
            for (const auto &key : entry.action->shortcuts())
                keys.append(key.toString(QKeySequence::NativeText));
            const auto shortcuts = keys.join(QStringLiteral(" / "));
            const auto searchable =
                title + ' ' + entry.alias + ' ' + entry.location + ' ' + shortcuts;
            if (!std::all_of(words.cbegin(), words.cend(), [&](const auto &word)
                             { return searchable.contains(word, Qt::CaseInsensitive); }))
                continue;
            const int row = results.size();
            auto *item = m_list->item(row);
            if (!item)
                item = new QListWidgetItem(m_list);
            if (item->text() != title)
                item->setText(title);
            const auto icon = entry.action->icon();
            if (m_results.value(row) != entry.action ||
                item->data(Qt::UserRole).toLongLong() != icon.cacheKey() ||
                paletteKey != m_paletteKey || pixelRatio != m_pixelRatio)
            {
                item->setIcon(resultIcon(icon));
                item->setData(Qt::UserRole, icon.cacheKey());
            }
            QString hint = title + QStringLiteral(" · ") + entry.location;
            if (!shortcuts.isEmpty())
                hint += QStringLiteral(" · ") + shortcuts;
            if (hint != item->toolTip())
            {
                item->setToolTip(hint);
                item->setData(Qt::AccessibleDescriptionRole, hint);
            }
            results.append(entry.action);
        }
        while (m_list->count() > results.size())
            delete m_list->takeItem(m_list->count() - 1);
        m_results = std::move(results);
        m_paletteKey = paletteKey;
        m_pixelRatio = pixelRatio;
        const bool empty = m_results.isEmpty();
        m_list->setVisible(!empty);
        m_empty->setVisible(empty);
        const int previous = resetPosition ? -1 : m_results.indexOf(selected);
        m_list->setCurrentRow(previous >= 0 || words.isEmpty() || empty ? previous : 0);
        m_list->doItemsLayout();
        scroll->setValue(offset);
        updatePaging();
    }

    void finishSearch(bool resetScroll = true)
    {
        m_query->clear();
        m_list->setCurrentRow(-1);
        if (resetScroll)
            m_list->horizontalScrollBar()->setValue(0);
        if (m_previousFocus && m_previousFocus->isVisible() && m_previousFocus->isEnabled())
            m_previousFocus->setFocus();
        else
            window()->setFocus();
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
        finishSearch(!m_query->text().isEmpty());
        if (action && action->isVisible() && action->isEnabled())
            action->trigger();
    }

    QMenuBar *m_bar;
    QPointer<QAction> m_file;
    QPointer<QWidget> m_account;
    Commands m_commands;
    QLineEdit *m_query;
    QListWidget *m_list;
    QLabel *m_empty;
    QToolButton *m_back;
    QToolButton *m_next;
    QTimer m_refresh;
    QList<QPointer<QAction>> m_results;
    QPointer<QWidget> m_previousFocus;
    bool m_composing = false;
    qint64 m_paletteKey = 0;
    qreal m_pixelRatio = 0;
};
} // namespace lingya
