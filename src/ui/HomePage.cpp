#include "ui/HomePage.h"
#include "graphics/ActionIcon.h"
#include "services/TemplateLibrary.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QStyle>
#include <QStylePainter>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace lingya
{
namespace
{
// 同名工程只显示足以区分它们的末几级目录，完整路径仍可从提示中查看。
QString distinguishingFolder(const QString &folder, const QStringList &folders)
{
    if (folders.size() < 2)
        return {};
    for (int levels = 1; levels <= folder.count('/') + 1; ++levels)
    {
        const QString tail = folder.section('/', -levels);
        if (tail.isEmpty())
            continue;
        if (std::none_of(
                folders.cbegin(), folders.cend(),
                [&](const QString &other)
                {
                    return other != folder &&
                           other.section('/', -levels).compare(tail, Qt::CaseInsensitive) == 0;
                }))
            return QDir::toNativeSeparators(tail);
    }
    return QDir::toNativeSeparators(folder);
}

QIcon preview(const QString &kind, const QColor &accent)
{
    QPixmap image(480, 224);
    image.setDevicePixelRatio(2);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(accent, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(QColor("#DDF2E7"));
    const auto node = [&p](qreal x, qreal y, qreal w = 38)
    { p.drawRoundedRect(QRectF(x, y, w, 24), 7, 7); };
    const auto line = [&p](qreal x, qreal y, qreal a, qreal b)
    { p.drawLine(QPointF(x, y), QPointF(a, b)); };
    if (kind == "fishbone")
    {
        line(26, 56, 206, 56);
        for (int x : {64, 112, 160})
        {
            line(x, 56, x - 22, 24);
            line(x, 56, x - 22, 88);
        }
        node(190, 44, 42);
    }
    else if (kind == "flowchart")
    {
        node(8, 44);
        node(94, 44);
        node(180, 44);
        line(46, 56, 94, 56);
        line(132, 56, 180, 56);
        line(87, 51, 94, 56);
        line(87, 61, 94, 56);
        line(173, 51, 180, 56);
        line(173, 61, 180, 56);
    }
    else if (kind == "gantt")
    {
        p.setPen(QPen(QColor("#DDE6DF"), 1));
        for (int x = 30; x < 230; x += 36)
            line(x, 12, x, 102);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawRoundedRect(QRectF(30, 18, 82, 18), 5, 5);
        p.setBrush(QColor("#91CEB3"));
        p.drawRoundedRect(QRectF(78, 46, 90, 18), 5, 5);
        p.setBrush(QColor("#DDF2E7"));
        p.drawRoundedRect(QRectF(142, 74, 60, 18), 5, 5);
    }
    else
    {
        for (const QPointF a :
             {QPointF(60, 24), QPointF(60, 86), QPointF(190, 24), QPointF(190, 86)})
        {
            line(120, 56, a.x(), a.y());
            node(a.x() - 26, a.y() - 12, 52);
        }
        p.setBrush(accent);
        node(92, 43, 56);
    }
    return QIcon(image);
}

// 卡片仍是原生按钮，键盘激活、焦点顺序和屏幕阅读器沿用 Qt 行为。
class TemplateButton final : public QPushButton
{
  public:
    TemplateButton(const QString &title, const QString &hint, const QColor &tint, QWidget *parent)
        : QPushButton(title, parent), m_hint(hint), m_tint(tint)
    {
        setAccessibleDescription(hint);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override
    {
        return {qMax(190, fontMetrics().horizontalAdvance(text()) + 70), 148};
    }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QStyleOptionButton option;
        initStyleOption(&option);
        option.text.clear();
        option.icon = {};
        QStylePainter painter(this);
        painter.drawControl(QStyle::CE_PushButton, option);
        painter.setRenderHint(QPainter::Antialiasing);
        if (isDown())
            painter.translate(0, 1);
        const QRect band = rect().adjusted(10, 10, -10, -64);
        auto wash = m_tint;
        wash.setAlpha(underMouse() ? 36 : 21);
        painter.setPen(Qt::NoPen);
        painter.setBrush(wash);
        painter.drawRoundedRect(band, 8, 8);
        const auto size = QSize(140, 66).boundedTo(band.size());
        const QRect artwork(band.center() - QPoint(size.width() / 2, size.height() / 2), size);
        icon().paint(&painter, artwork);
        const auto ink = palette().color(QPalette::ButtonText);
        auto label = font();
        label.setWeight(QFont::DemiBold);
        painter.setFont(label);
        painter.setPen(ink);
        painter.drawText(16, height() - 59, width() - 48, 26, Qt::AlignVCenter | Qt::AlignLeft,
                         text());
        label.setPixelSize(12);
        label.setWeight(QFont::Normal);
        painter.setFont(label);
        auto muted = ink;
        muted.setAlpha(195);
        painter.setPen(muted);
        painter.drawText(16, height() - 34, width() - 28, 20, Qt::AlignVCenter | Qt::AlignLeft,
                         m_hint);
        painter.setPen(QPen(underMouse() ? ink : muted, 1.6, Qt::SolidLine, Qt::RoundCap));
        const QPoint tip(width() - 18, height() - 44);
        painter.drawLine(tip - QPoint(11, 0), tip);
        painter.drawLine(tip - QPoint(4, 4), tip);
        painter.drawLine(tip - QPoint(4, -4), tip);
    }

  private:
    QString m_hint;
    QColor m_tint;
};

class ProjectBanner final : public QFrame
{
  public:
    using QFrame::QFrame;

  protected:
    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        if (width() < 500)
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        for (int x = width() - 15; x > width() * 0.45; x -= 16)
        {
            painter.setBrush(QColor(230, 255, 245, 4 + 48 * (x / qreal(width()) - 0.45)));
            for (int y = 14; y < height() - 8; y += 16)
                painter.drawEllipse(QPointF(x, y), 1.15, 1.15);
        }
    }
};
} // namespace

HomePage::HomePage(QWidget *parent) : QWidget(parent)
{
    setObjectName("homePage");
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *nav = new QWidget(this);
    m_navigation = nav;
    nav->setObjectName("homeNavigation");
    nav->setFixedWidth(164);
    auto *navLayout = new QVBoxLayout(nav);
    navLayout->setContentsMargins(12, 24, 12, 18);
    auto *brand = new QLabel(QStringLiteral("灵芽思维"), nav);
    brand->setObjectName("homeBrand");
    auto *brandRow = new QHBoxLayout;
    brandRow->setSpacing(5);
    auto *mark = new QLabel(nav);
    mark->setPixmap(chromeIcon(Glyph::Leaf, true).pixmap(QSize(22, 22), devicePixelRatioF()));
    brandRow->addWidget(mark);
    brandRow->addWidget(brand);
    brandRow->addStretch();
    navLayout->addLayout(brandRow);
    navLayout->addSpacing(28);
    auto *active = new QPushButton(chromeIcon(Glyph::Home, true), QStringLiteral("首页"), nav);
    active->setObjectName("homeActiveNavigation");
    active->setCheckable(true);
    active->setChecked(true);
    navLayout->addWidget(active);
    auto *recentNav = new QPushButton(QStringLiteral("最近工程"), nav);
    recentNav->setObjectName("homeRecentNavigation");
    recentNav->setIcon(chromeIcon(Glyph::Recent, true));
    navLayout->addWidget(recentNav);
    auto *cloud = new QPushButton(QStringLiteral("云端工程"), nav);
    cloud->setObjectName("homeCloudProjects");
    cloud->setIcon(chromeIcon(Glyph::Cloud, true));
    navLayout->addWidget(cloud);
    connect(cloud, &QPushButton::clicked, this, &HomePage::cloudRequested);
    auto *importMap =
        new QPushButton(chromeIcon(Glyph::Open, true), QStringLiteral("导入导图"), nav);
    importMap->setObjectName("homeImport");
    importMap->setToolTip(QStringLiteral("导入 XMind、OPML 或 FreeMind 文件"));
    navLayout->addWidget(importMap);
    connect(importMap, &QPushButton::clicked, this, &HomePage::importRequested);
    navLayout->addStretch();
    auto *preferences = new QPushButton(QStringLiteral("设置与帮助"), nav);
    preferences->setObjectName("homePreferences");
    preferences->setIcon(chromeIcon(Glyph::Preferences, true));
    navLayout->addWidget(preferences);
    connect(preferences, &QPushButton::clicked, this, &HomePage::preferencesRequested);
    root->addWidget(nav);
    auto *scroll = new QScrollArea(this);
    connect(active, &QPushButton::clicked, this,
            [this, active, scroll]
            {
                active->setChecked(true);
                m_recentSearch->clear();
                scroll->ensureVisible(0, 0);
            });
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *main = new QWidget(scroll);
    main->setObjectName("homeWorkspace");
    auto *content = new QVBoxLayout(main);
    m_sections = content;
    content->setContentsMargins(36, 30, 36, 30);
    content->setSpacing(22);
    content->setAlignment(Qt::AlignTop);
    auto *hero = new ProjectBanner(main);
    hero->setObjectName("homeHero");
    auto *coverRow = new QHBoxLayout(hero);
    coverRow->setContentsMargins(24, 22, 24, 22);
    coverRow->setSpacing(16);
    auto *heroLayout = new QVBoxLayout;
    heroLayout->setSpacing(8);
    coverRow->addLayout(heroLayout, 1);
    m_cover = new QLabel(hero);
    m_cover->setObjectName("homeCurrentPreview");
    m_cover->setAccessibleName(QStringLiteral("当前工作表预览"));
    m_cover->setFixedSize(190, 100);
    m_cover->setAlignment(Qt::AlignCenter);
    coverRow->addWidget(m_cover);
    auto *projectHeading = new QLabel(QStringLiteral("当前工程"), hero);
    projectHeading->setObjectName("homeProjectHeading");
    projectHeading->setProperty("secondary", true);
    heroLayout->addWidget(projectHeading);
    m_current = new QLabel(hero);
    m_current->setObjectName("homeCurrentProject");
    m_current->setTextFormat(Qt::PlainText);
    m_current->setWordWrap(true);
    setCurrentTitle({});
    heroLayout->addWidget(m_current);
    auto *actions = new QHBoxLayout;
    auto *resume = new QPushButton(QStringLiteral("继续编辑"), hero);
    resume->setIcon(chromeIcon(Glyph::Edit));
    resume->setObjectName("homeContinue");
    resume->setProperty("primary", true);
    connect(resume, &QPushButton::clicked, this, &HomePage::continueRequested);
    actions->addWidget(resume);
    auto *open = new QPushButton(QStringLiteral("打开工程"), hero);
    open->setObjectName("homeOpenProject");
    connect(open, &QPushButton::clicked, this, &HomePage::openRequested);
    actions->addWidget(open);
    actions->addStretch();
    heroLayout->addLayout(actions);
    content->addWidget(hero);
    auto *heading = new QLabel(QStringLiteral("从模板开始"), main);
    heading->setObjectName("homeTemplatesHeading");
    heading->setProperty("sectionTitle", true);
    auto *templateHeader = new QHBoxLayout;
    templateHeader->addWidget(heading);
    templateHeader->addStretch();
    auto *gallery = new QPushButton(
        QStringLiteral("全部 %1 个模板").arg(TemplateLibrary::entries().size()), main);
    gallery->setObjectName("homeTemplateLibrary");
    templateHeader->addWidget(gallery);
    content->addLayout(templateHeader);
    connect(gallery, &QPushButton::clicked, this, &HomePage::templateGalleryRequested);
    auto *cards = new QWidget(main);
    m_cardLayout = new QGridLayout(cards);
    m_cardLayout->setContentsMargins(0, 0, 0, 0);
    m_cardLayout->setSpacing(14);
    const QStringList kinds{"mindmap", "fishbone", "flowchart", "gantt"};
    const QStringList names{QStringLiteral("思维导图"), QStringLiteral("鱼骨图"),
                            QStringLiteral("流程图"), QStringLiteral("甘特图")};
    const QStringList hints{QStringLiteral("梳理知识与想法"), QStringLiteral("分析问题与成因"),
                            QStringLiteral("设计步骤与分支"), QStringLiteral("安排任务与进度")};
    const QVector<QColor> tints{QColor("#298969"), QColor("#4C80C3"), QColor("#8361AC"),
                                QColor("#BF812F")};
    for (int i = 0; i < kinds.size(); ++i)
    {
        auto *button = new TemplateButton(names.at(i), hints.at(i), tints.at(i), cards);
        button->setObjectName(QStringLiteral("homeTemplate_") + kinds.at(i));
        button->setProperty("templateCard", true);
        button->setProperty("diagramKind", kinds.at(i));
        button->setIcon(preview(kinds.at(i), m_previewAccent));
        button->setIconSize(QSize(100, 48));
        button->setFixedHeight(148);
        button->setMinimumWidth(0);
        connect(button, &QPushButton::clicked, this,
                [this, kind = kinds.at(i)] { emit templateRequested(kind); });
        m_cards.append(button);
    }
    arrangeCards();
    content->addWidget(cards);
    m_recentSection = new QWidget(main);
    auto *recentLayout = new QVBoxLayout(m_recentSection);
    recentLayout->setContentsMargins(0, 0, 0, 0);
    auto *recentHeader = new QHBoxLayout;
    auto *recentHeading = new QLabel(QStringLiteral("最近工程"), m_recentSection);
    recentHeading->setObjectName("homeRecentsHeading");
    recentHeading->setProperty("sectionTitle", true);
    recentHeader->addWidget(recentHeading);
    recentHeader->addStretch();
    m_recentSearch = new QLineEdit(m_recentSection);
    m_recentSearch->setObjectName("homeRecentSearch");
    m_recentSearch->setAccessibleName(QStringLiteral("搜索最近工程"));
    m_recentSearch->setPlaceholderText(QStringLiteral("搜索名称或文件夹"));
    m_recentSearch->setToolTip(QStringLiteral("搜索最近工程（Ctrl+F）"));
    m_recentSearch->setClearButtonEnabled(true);
    recentHeader->addWidget(m_recentSearch, 2);
    recentLayout->addLayout(recentHeader);
    m_empty = new QLabel(m_recentSection);
    m_empty->setObjectName("homeRecentEmpty");
    m_empty->setWordWrap(true);
    recentLayout->addWidget(m_empty);
    m_recents = new QListWidget(m_recentSection);
    m_recents->setObjectName("homeRecentFiles");
    m_recents->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_recents->setTextElideMode(Qt::ElideNone);
    m_recents->setWordWrap(true);
    m_recents->setResizeMode(QListView::Adjust);
    m_recents->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_recents->setIconSize(QSize(92, 44));
    m_recents->setContextMenuPolicy(Qt::CustomContextMenu);
    recentLayout->addWidget(m_recents);
    content->addWidget(m_recentSection);
    content->addStretch(1);
    connect(m_recents, &QListWidget::itemActivated, this, [this](QListWidgetItem *item)
            { emit recentRequested(item->data(Qt::UserRole).toString()); });
    connect(m_recents, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &point)
            {
                auto *item = m_recents->itemAt(point);
                if (!item)
                    return;
                const auto path = item->data(Qt::UserRole).toString();
                const bool pinned = item->data(Qt::UserRole + 1).toBool();
                QMenu menu(m_recents);
                menu.addAction(QStringLiteral("打开工程"),
                               [this, path] { emit recentRequested(path); });
                menu.addAction(pinned ? QStringLiteral("取消置顶") : QStringLiteral("置顶"),
                               [this, path, pinned] { emit recentPinRequested(path, !pinned); })
                    ->setObjectName("pinRecentFile");
                menu.addAction(QStringLiteral("移除记录"),
                               [this, path] { emit removeRecentRequested(path); })
                    ->setObjectName("removeRecentFile");
                menu.exec(m_recents->viewport()->mapToGlobal(point));
            });
    connect(m_recentSearch, &QLineEdit::textChanged, this, &HomePage::filterRecents);
    connect(m_recentSearch, &QLineEdit::returnPressed, this,
            [this]
            {
                const auto *item = m_recents->currentItem();
                if (item && !item->isHidden())
                    emit recentRequested(item->data(Qt::UserRole).toString());
            });
    auto *down = new QShortcut(QKeySequence(Qt::Key_Down), m_recentSearch);
    down->setContext(Qt::WidgetShortcut);
    connect(down, &QShortcut::activated, this,
            [this]
            {
                if (m_recents->isVisible())
                    m_recents->setFocus();
            });
    const auto focusRecent = [this, scroll]
    {
        scroll->ensureWidgetVisible(m_recentSection);
        if (m_recentSearch->isVisible())
        {
            m_recentSearch->setFocus();
            m_recentSearch->selectAll();
        }
    };
    connect(recentNav, &QPushButton::clicked, this, focusRecent);
    auto *find = new QShortcut(QKeySequence::Find, this);
    find->setContext(Qt::WidgetWithChildrenShortcut);
    connect(find, &QShortcut::activated, this, focusRecent);
    filterRecents();
    scroll->setWidget(main);
    root->addWidget(scroll, 1);
}

void HomePage::setRecentFiles(const QVector<QString> &paths, const QStringList &pinned,
                              const std::function<QIcon(const QString &)> &thumbnail)
{
    const auto generation = ++m_recentGeneration;
    m_recents->clear();
    const QIcon placeholder = m_cards.first()->icon();
    QHash<QString, QStringList> foldersByTitle;
    for (const auto &path : paths)
    {
        const QFileInfo info(path);
        foldersByTitle[info.completeBaseName().toCaseFolded()].append(info.absolutePath());
    }
    for (const QString &path : paths)
    {
        const QFileInfo info(path);
        const bool isPinned = pinned.contains(path, Qt::CaseInsensitive);
        QString title = info.completeBaseName();
        const auto folder =
            distinguishingFolder(info.absolutePath(), foldersByTitle.value(title.toCaseFolded()));
        if (!folder.isEmpty())
            title += QStringLiteral("  ·  ") + folder;
        if (isPinned)
            title.prepend(QStringLiteral("置顶 · "));
        const QString modified =
            info.isFile()
                ? QStringLiteral("修改于 %1").arg(info.lastModified().toString("yyyy-MM-dd HH:mm"))
                : QStringLiteral("文件已移动或删除");
        auto *item = new QListWidgetItem(placeholder, title + '\n' + modified, m_recents);
        item->setData(Qt::UserRole, path);
        item->setData(Qt::UserRole + 1, isPinned);
        item->setToolTip(path);
        // 大工程保留通用缩略图。小工程逐项加载，首页打开后再刷新预览。
        if (info.isFile() && info.size() <= 512 * 1024)
        {
            QTimer::singleShot(m_recents->count() * 12, this,
                               [this, generation, path, thumbnail]
                               {
                                   if (generation != m_recentGeneration || !isVisible())
                                       return;
                                   const QIcon icon = thumbnail(path);
                                   if (icon.isNull())
                                       return;
                                   for (int i = 0; i < m_recents->count(); ++i)
                                   {
                                       auto *row = m_recents->item(i);
                                       if (row->data(Qt::UserRole).toString() == path)
                                           row->setIcon(icon);
                                   }
                               });
        }
    }
    const int preferredIndex = paths.isEmpty() ? m_sections->count() - 2 : 1;
    if (m_sections->indexOf(m_recentSection) != preferredIndex)
    {
        m_sections->removeWidget(m_recentSection);
        m_sections->insertWidget(preferredIndex, m_recentSection);
    }
    if (paths.isEmpty())
        m_recentSearch->clear();
    filterRecents();
}

void HomePage::filterRecents()
{
    const auto terms = QDir::fromNativeSeparators(m_recentSearch->text())
                           .simplified()
                           .split(' ', Qt::SkipEmptyParts);
    QListWidgetItem *first = nullptr;
    for (int i = 0; i < m_recents->count(); ++i)
    {
        auto *item = m_recents->item(i);
        const auto path = QDir::fromNativeSeparators(item->data(Qt::UserRole).toString());
        const bool matches = std::all_of(terms.cbegin(), terms.cend(), [&](const QString &term)
                                         { return path.contains(term, Qt::CaseInsensitive); });
        item->setHidden(!matches);
        if (matches)
        {
            if (!first)
                first = item;
        }
    }
    m_recents->setCurrentItem(first);
    m_recents->setVisible(first != nullptr);
    sizeRecentRows();
    m_recentSearch->setVisible(m_recents->count() > 0);
    m_empty->setText(m_recents->count()
                         ? QStringLiteral("未找到匹配的最近工程。")
                         : QStringLiteral("还没有最近工程\n打开或保存的工程会显示在这里。"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setVisible(!first);
}

void HomePage::sizeRecentRows()
{
    const int available = qMax(70, m_recents->width() - m_recents->iconSize().width() - 60);
    const auto metrics = m_recents->fontMetrics();
    int height = 2 * m_recents->frameWidth();
    int visible = 0;
    for (int i = 0; i < m_recents->count(); ++i)
    {
        auto *item = m_recents->item(i);
        const int textHeight =
            metrics
                .boundingRect(QRect(0, 0, available, 10000),
                              Qt::TextWordWrap | Qt::TextWrapAnywhere, item->text())
                .height();
        const int rowHeight = qMax(68, textHeight + 22);
        if (item->sizeHint().height() != rowHeight)
            item->setSizeHint(QSize(0, rowHeight));
        if (!item->isHidden() && ++visible <= 3)
            height += rowHeight;
    }
    if (visible)
        m_recents->setFixedHeight(qMin(height, 280));
}

void HomePage::setCurrentTitle(const QString &title, const QIcon &preview)
{
    m_current->setText(title.trimmed().isEmpty() ? QStringLiteral("未命名导图") : title);
    m_cover->setPixmap(preview.pixmap(QSize(174, 84), devicePixelRatioF()));
    m_cover->setVisible(!preview.isNull() && width() >= 760);
}

void HomePage::setPreviewAccent(const QColor &accent)
{
    if (!accent.isValid() || accent == m_previewAccent)
        return;
    m_previewAccent = accent;
    if (m_cards.isEmpty())
        return;
    const auto previous = m_cards.first()->icon().cacheKey();
    for (auto *button : m_cards)
        button->setIcon(preview(button->property("diagramKind").toString(), accent));
    if (m_recents)
        for (int i = 0; i < m_recents->count(); ++i)
            if (m_recents->item(i)->icon().cacheKey() == previous)
                m_recents->item(i)->setIcon(m_cards.first()->icon());
}

void HomePage::arrangeCards()
{
    const auto margins = m_sections->contentsMargins();
    const int space = width() - m_navigation->width() - margins.left() - margins.right() -
                      style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    int cardWidth = 205;
    for (const auto *button : m_cards)
        cardWidth = qMax(cardWidth, button->sizeHint().width());
    const int spacing = m_cardLayout->horizontalSpacing();
    const int columns = space >= 4 * cardWidth + 3 * spacing ? 4
                        : space >= 2 * cardWidth + spacing   ? 2
                                                             : 1;
    if (columns == m_columns)
        return;
    m_columns = columns;
    for (int i = 0; i < m_cards.size(); ++i)
    {
        m_cardLayout->removeWidget(m_cards.at(i));
        m_cardLayout->addWidget(m_cards.at(i), i / columns, i % columns);
    }
}

void HomePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const bool compact = width() < 900;
    m_navigation->setFixedWidth(compact ? 132 : 164);
    const int margin = compact ? 16 : 32;
    m_sections->setContentsMargins(margin, compact ? 16 : 26, margin, margin);
    m_cover->setVisible(!m_cover->pixmap().isNull() && width() >= 760);
    arrangeCards();
    layout()->activate();
    if (event->size().width() != event->oldSize().width())
        QTimer::singleShot(0, this, &HomePage::sizeRecentRows);
}
} // namespace lingya
