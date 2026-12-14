#include "app/MainWindow.h"
#include "graphics/ActionIcon.h"

#include "app/StyleChoices.h"
#include "charts/GanttView.h"
#include "document/ProjectDocument.h"
#include "graphics/NodeItem.h"
#include "ui/CommandSearch.h"
#include <QAction>
#include <QComboBox>
#include <QDockWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStylePainter>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace lingya
{
namespace
{
constexpr int kNarrowRibbonWidth = 1120;
constexpr int kFullRibbonMinimumHeight = 132;

class ChromeButton final : public QToolButton
{
  public:
    using QToolButton::QToolButton;

  protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (!isEnabled() || palette().buttonText().color().lightness() < 145 || icon().isNull())
            return QToolButton::paintEvent(event);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        auto tinted = option.icon.pixmap(option.iconSize, devicePixelRatioF());
        QPainter ink(&tinted);
        ink.setCompositionMode(QPainter::CompositionMode_SourceIn);
        ink.fillRect(tinted.rect(), QColor("#85DDB9"));
        ink.end();
        option.icon = QIcon(tinted);
        QStylePainter painter(this);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

QToolButton *actionButton(QAction *action, const QString &label, Glyph glyph, QWidget *parent,
                          bool compact = false)
{
    if (!action)
        return nullptr;
    action->setIcon(chromeIcon(glyph));
    QString hint = action->text();
    hint.remove(QLatin1Char('&'));
    if (action->objectName() == "undoEdit" || action->objectName() == "redoEdit")
        hint = label;
    if (!action->shortcut().isEmpty())
        hint += QStringLiteral(" · ") + action->shortcut().toString(QKeySequence::NativeText);
    action->setToolTip(hint);
    auto *button = new ChromeButton(parent);
    button->setObjectName(QStringLiteral("chrome_") + action->objectName());
    button->setDefaultAction(action);
    // 同一动作可出现在多个入口；短标签属于按钮，不回写共享QAction。
    button->setText(label);
    QObject::connect(action, &QAction::changed, button,
                     [button, label] { button->setText(label); });
    button->setAccessibleName(label);
    button->setToolButtonStyle(compact ? Qt::ToolButtonTextBesideIcon
                                       : Qt::ToolButtonTextUnderIcon);
    button->setIconSize(QSize(compact ? 18 : 24, compact ? 18 : 24));
    button->setProperty("compact", compact);
    button->setAutoRaise(true);
    return button;
}

struct ToolSpec
{
    const char *action;
    QString label;
    Glyph icon;
};

QList<SearchableCommand> availableCommands(QTabWidget *tabs, const QList<QMenu *> &menus,
                                           QMenu *recentFiles, bool home)
{
    QList<SearchableCommand> commands;
    QSet<QAction *> seen;
    const auto append = [&](QAction *action, const QString &path, const QString &alias = {})
    {
        if (!action || action->isSeparator() || !action->isVisible() || !action->isEnabled() ||
            seen.contains(action))
            return;
        seen.insert(action);
        commands.append({action, path, alias});
    };
    // 顶栏先列出文件菜单的常用操作，其余命令按当前功能区和其他可见页排序。
    const auto *file = menus.first();
    for (auto *action : file->actions())
        if (!action->menu())
            append(action, commandCaption(file->title()));
    if (!home)
        for (int offset = 0; offset < tabs->count(); ++offset)
        {
            const int page = (tabs->currentIndex() + offset) % tabs->count();
            if (!tabs->isTabVisible(page))
                continue;
            for (auto *group : tabs->widget(page)->findChildren<QFrame *>())
            {
                if (!group->property("ribbonGroup").toBool())
                    continue;
                const auto path =
                    tabs->tabText(page) + QStringLiteral(" › ") + group->accessibleName();
                for (auto *button : group->findChildren<QToolButton *>())
                    append(button->defaultAction(), path, button->text());
            }
        }
    const auto visit = [&](auto &&self, QMenu *menu, const QString &path, bool fileMenu) -> void
    {
        for (auto *action : menu->actions())
        {
            if (!action->isVisible() || !action->isEnabled())
                continue;
            if (auto *child = action->menu())
            {
                if (child != recentFiles)
                    self(self, child, path + QStringLiteral(" › ") + commandCaption(child->title()),
                         fileMenu);
            }
            else if (!home || fileMenu || !action->objectName().isEmpty())
                append(action, path);
        }
    };
    for (auto *menu : menus)
    {
        const bool fileMenu = menu == menus.first();
        const auto title = commandCaption(menu->title());
        const auto path = fileMenu ? title
                          : home   ? QStringLiteral("首页")
                                   : QStringLiteral("更多 › ") + title;
        visit(visit, menu, path, fileMenu);
    }
    return commands;
}

void fitRibbonGroups(QTabWidget *tabs)
{
    auto *page = qobject_cast<QScrollArea *>(tabs->currentWidget());
    if (!page)
    {
        return;
    }
    auto *layout = qobject_cast<QHBoxLayout *>(page->widget()->layout());
    const bool iconOnly = tabs->property("iconOnly").toBool();
    int remaining = page->viewport()->width() - layout->contentsMargins().left() -
                    layout->contentsMargins().right();
    for (int i = 0; i < layout->count(); ++i)
    {
        auto *group = layout->itemAt(i)->widget();
        if (!group)
        {
            continue;
        }
        const int width = group->sizeHint().width() + layout->spacing();
        const bool visible = !iconOnly || width <= remaining;
        group->setVisible(visible);
        if (visible)
        {
            remaining -= width;
        }
    }
    if (iconOnly)
    {
        page->horizontalScrollBar()->setValue(0);
    }
}

void installDockTitle(QDockWidget *dock)
{
    auto *title = new QWidget(dock);
    title->setObjectName("dockTitleControls");
    auto *row = new QHBoxLayout(title);
    row->setContentsMargins(10, 4, 6, 4);
    row->setSpacing(4);
    auto *caption = new QLabel(dock->windowTitle(), title);
    caption->setTextFormat(Qt::PlainText);
    row->addWidget(caption, 1);
    auto *floating = new QToolButton(title);
    floating->setObjectName("dockFloat");
    floating->setIcon(QIcon(":/lingya/icons/controls/float.png"));
    auto *close = new QToolButton(title);
    close->setObjectName("dockClose");
    close->setIcon(QIcon(":/lingya/icons/controls/close.png"));
    for (auto *button : {floating, close})
    {
        button->setIconSize(QSize(18, 18));
        button->setFixedSize(28, 28);
        row->addWidget(button);
    }
    close->setToolTip(QStringLiteral("关闭面板"));
    close->setAccessibleName(close->toolTip());
    const auto update = [dock, floating, close]
    {
        floating->setToolTip(dock->isFloating() ? QStringLiteral("停靠面板")
                                                : QStringLiteral("浮动面板"));
        floating->setAccessibleName(floating->toolTip());
        floating->setVisible(dock->features().testFlag(QDockWidget::DockWidgetFloatable));
        close->setVisible(dock->features().testFlag(QDockWidget::DockWidgetClosable));
    };
    QObject::connect(floating, &QToolButton::clicked, dock,
                     [dock] { dock->setFloating(!dock->isFloating()); });
    QObject::connect(close, &QToolButton::clicked, dock, &QDockWidget::close);
    QObject::connect(dock, &QDockWidget::topLevelChanged, title, update);
    QObject::connect(dock, &QDockWidget::featuresChanged, title, update);
    QObject::connect(dock, &QDockWidget::windowTitleChanged, caption, &QLabel::setText);
    dock->setTitleBarWidget(title);
    update();
}
} // namespace

void MainWindow::buildEditorChrome()
{
    auto *account = new ChromeButton(menuBar());
    account->setObjectName("accountCornerButton");
    m_onlineAccountAction->setIcon(chromeIcon(Glyph::Account));
    account->setDefaultAction(m_onlineAccountAction);
    account->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    account->setIconSize(QSize(18, 18));
    account->setFocusPolicy(Qt::StrongFocus);
    account->setCursor(Qt::PointingHandCursor);
    const auto updateAccountLabel = [account, action = m_onlineAccountAction]
    {
        account->setText(action->iconText());
        account->setAccessibleName(action->iconText());
    };
    connect(m_onlineAccountAction, &QAction::changed, account, updateAccountLabel);
    updateAccountLabel();
    menuBar()->setCornerWidget(account, Qt::TopRightCorner);

    auto *toolbar = findChild<QToolBar *>("editorToolbar");
    toolbar->clear();
    toolbar->setFloatable(false);
    auto *shell = new QWidget(toolbar);
    shell->setObjectName("editorRibbon");
    shell->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *row = new QHBoxLayout(shell);
    row->setContentsMargins(12, 0, 8, 0);
    row->setSpacing(12);
    auto *brand = new QWidget(shell);
    auto *brandLayout = new QVBoxLayout(brand);
    brandLayout->setContentsMargins(8, 0, 8, 0);
    brandLayout->setSpacing(4);
    brandLayout->setAlignment(Qt::AlignCenter);
    auto *mark = new QLabel(brand);
    mark->setObjectName("brandMark");
    mark->setFixedHeight(36);
    mark->setPixmap(chromeIcon(Glyph::Leaf).pixmap(32, 32));
    mark->setAlignment(Qt::AlignCenter);
    auto *name = new QLabel(QStringLiteral("灵芽思维"), brand);
    name->setObjectName("brandName");
    name->setFixedHeight(26);
    name->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(mark);
    brandLayout->addWidget(name);
    row->addWidget(brand);
    auto *tabs = new QTabWidget(shell);
    m_ribbonTabs = tabs;
    tabs->setObjectName("ribbonTabs");
    tabs->tabBar()->setObjectName("ribbonTabBar");
    tabs->tabBar()->setExpanding(false);
    tabs->tabBar()->setDrawBase(false);
    tabs->setMinimumWidth(0);
    tabs->setMinimumHeight(kFullRibbonMinimumHeight);
    row->addWidget(tabs, 1);
    connect(tabs, &QTabWidget::currentChanged, tabs,
            [tabs] { QTimer::singleShot(0, tabs, [tabs] { fitRibbonGroups(tabs); }); });
    auto *more = new ChromeButton(shell);
    more->setObjectName("ribbonMore");
    more->setIcon(chromeIcon(Glyph::Grid));
    more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    more->setText(QStringLiteral("更多"));
    more->setAccessibleName(QStringLiteral("更多编辑命令"));
    more->setPopupMode(QToolButton::InstantPopup);
    auto *moreMenu = new QMenu(more);
    more->setMenu(moreMenu);
    row->addWidget(more, 0, Qt::AlignVCenter);
    toolbar->addWidget(shell);

    // 保留各命令及其快捷键，菜单栏只占用一个“文件”入口。
    QList<QMenu *> categories;
    for (auto *action : menuBar()->actions())
    {
        auto *category = action->menu();
        if (!category || findChild<QAction *>("newProject")->parent() == category)
            continue;
        categories.append(category);
        menuBar()->removeAction(action);
        for (auto *command : category->findChildren<QAction *>())
        {
            if (!command->shortcuts().isEmpty())
                addAction(command);
        }
    }
    auto commandMenus = categories;
    commandMenus.prepend(qobject_cast<QMenu *>(findChild<QAction *>("newProject")->parent()));
    auto *findCommand = new QAction(chromeIcon(Glyph::Search), QStringLiteral("查找命令"), this);
    findCommand->setObjectName("showCommandSearch");
    findCommand->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    addAction(findCommand);
    auto *compactRibbon = new QAction(QStringLiteral("紧凑功能区"), tabs);
    compactRibbon->setObjectName("compactRibbon");
    compactRibbon->setCheckable(true);
    connect(compactRibbon, &QAction::toggled, this,
            [this, tabs](bool checked)
            {
                tabs->setProperty("preferCompact", checked);
                resizeEditorChrome();
            });
    connect(moreMenu, &QMenu::aboutToShow, this,
            [tabs, moreMenu, categories, compactRibbon]
            {
                moreMenu->clear();
                if (tabs->property("iconOnly").toBool())
                {
                    fitRibbonGroups(tabs);
                    for (auto *box : tabs->currentWidget()->findChildren<QFrame *>())
                    {
                        if (!box->property("ribbonGroup").toBool() || !box->isHidden())
                            continue;
                        moreMenu->addSection(box->accessibleName());
                        for (auto *button : box->findChildren<QToolButton *>())
                            if (auto *action = button->defaultAction())
                                moreMenu->addAction(action);
                    }
                    if (!moreMenu->isEmpty())
                        moreMenu->addSeparator();
                }
                for (auto *category : categories)
                    moreMenu->addMenu(category);
                if (tabs->window()->width() >= kNarrowRibbonWidth)
                {
                    moreMenu->addSeparator();
                    moreMenu->addAction(compactRibbon);
                }
            });

    const auto page = [tabs](const QString &title)
    {
        auto *scroll = new QScrollArea(tabs);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *content = new QWidget(scroll);
        content->setObjectName("ribbonPage");
        auto *layout = new QHBoxLayout(content);
        layout->setContentsMargins(0, 0, 0, 2);
        layout->setSpacing(8);
        layout->addStretch();
        scroll->setWidget(content);
        tabs->addTab(scroll, title);
        return layout;
    };
    const auto group =
        [this](QHBoxLayout *layout, const QString &title, std::initializer_list<ToolSpec> specs)
    {
        auto *box = new QFrame;
        box->setProperty("ribbonGroup", true);
        box->setAccessibleName(title);
        auto *column = new QVBoxLayout(box);
        column->setContentsMargins(8, 2, 8, 0);
        column->setSpacing(0);
        auto *buttons = new QHBoxLayout;
        buttons->setSpacing(2);
        for (const auto &spec : specs)
            if (auto *button =
                    actionButton(findChild<QAction *>(spec.action), spec.label, spec.icon, box))
                buttons->addWidget(button);
        column->addLayout(buttons);
        auto *caption = new QLabel(title, box);
        caption->setObjectName("ribbonGroupCaption");
        caption->setProperty("secondary", true);
        caption->setAlignment(Qt::AlignCenter);
        column->addWidget(caption);
        layout->insertWidget(layout->count() - 1, box);
    };
    auto *start = page(QStringLiteral("开始"));
    group(start, QStringLiteral("主题"),
          {{"addChildTopic", QStringLiteral("子主题"), Glyph::Branch},
           {"addSiblingTopic", QStringLiteral("同级"), Glyph::Sibling},
           {"renameTopic", QStringLiteral("改名"), Glyph::Edit},
           {"deleteTopic", QStringLiteral("删除"), Glyph::Delete}});
    group(start, QStringLiteral("剪贴板"),
          {{"copyTopic", QStringLiteral("复制"), Glyph::Copy},
           {"cutTopic", QStringLiteral("剪切"), Glyph::Cut},
           {"pasteTopic", QStringLiteral("粘贴"), Glyph::Paste}});
    group(start, QStringLiteral("历史"),
          {{"undoEdit", QStringLiteral("撤销"), Glyph::Undo},
           {"redoEdit", QStringLiteral("重做"), Glyph::Redo}});
    group(start, QStringLiteral("结构"),
          {{"showTemplateGallery", QStringLiteral("模板"), Glyph::Templates}});
    group(start, QStringLiteral("查找"),
          {{"showSearch", QStringLiteral("查找替换"), Glyph::Search}});
    auto *insert = page(QStringLiteral("插入"));
    group(insert, QStringLiteral("主题信息"),
          {{"editNodeProperties", QStringLiteral("属性"), Glyph::Note},
           {"editNodeTags", QStringLiteral("标签"), Glyph::Tag},
           {"openNodeLink", QStringLiteral("链接"), Glyph::Link}});
    group(insert, QStringLiteral("关系与分组"),
          {{"editRelations", QStringLiteral("关系线"), Glyph::Relation},
           {"editAnnotations", QStringLiteral("外框概要"), Glyph::Frame},
           {"editComments", QStringLiteral("批注"), Glyph::Comment}});
    group(insert, QStringLiteral("图片"),
          {{"insertCanvasImage", QStringLiteral("画布图片"), Glyph::Image},
           {"insertNodeImageAction", QStringLiteral("节点图片"), Glyph::NodeImage}});
    group(insert, QStringLiteral("任务与复习"),
          {{"linkSelectedTask", QStringLiteral("设为任务"), Glyph::Task},
           {"addReviewCard", QStringLiteral("复习卡片"), Glyph::Cards}});

    auto *propertyDock = new QDockWidget(QStringLiteral("属性"), this);
    propertyDock->setObjectName("propertyDock");
    propertyDock->setMinimumWidth(256);
    propertyDock->setMaximumWidth(340);
    auto *property = new QWidget(propertyDock);
    property->setObjectName("propertyContent");
    auto *propertyLayout = new QVBoxLayout(property);
    propertyLayout->setContentsMargins(12, 12, 12, 12);
    auto *selection = new QLabel(property);
    selection->setObjectName("propertySelection");
    selection->setTextFormat(Qt::PlainText);
    selection->setWordWrap(true);
    selection->setMaximumHeight(64);
    propertyLayout->addWidget(selection);
    auto *propertyTabs = new QTabWidget(property);
    propertyTabs->setObjectName("propertyTabs");
    propertyLayout->addWidget(propertyTabs, 1);
    const auto propertyPage = [propertyTabs](const QString &title)
    {
        auto *scroll = new QScrollArea(propertyTabs);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *content = new QWidget(scroll);
        content->setObjectName("propertyPage");
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(8, 16, 8, 16);
        layout->setSpacing(12);
        layout->addStretch();
        scroll->setWidget(content);
        propertyTabs->addTab(scroll, title);
        return layout;
    };
    const auto section = [this](QVBoxLayout *layout, const QString &title, const char *summaryName,
                                std::initializer_list<ToolSpec> specs)
    {
        auto *box = new QWidget;
        auto *column = new QVBoxLayout(box);
        column->setContentsMargins(0, 0, 0, 8);
        auto *heading = new QLabel(title, box);
        heading->setProperty("sectionTitle", true);
        column->addWidget(heading);
        auto *summary = new QLabel(box);
        summary->setObjectName(QString::fromLatin1(summaryName));
        summary->setTextFormat(Qt::PlainText);
        summary->setWordWrap(true);
        summary->setMaximumHeight(104);
        summary->setProperty("secondary", true);
        column->addWidget(summary);
        for (const auto &spec : specs)
            if (auto *button = actionButton(findChild<QAction *>(spec.action), spec.label,
                                            spec.icon, box, true))
                column->addWidget(button, 0, Qt::AlignLeft);
        layout->insertWidget(layout->count() - 1, box);
    };
    auto *style = propertyPage(QStringLiteral("样式"));
    buildInlineStyle(style);
    section(style, QStringLiteral("工作表默认"), "sheetStyleSummary",
            {{"editSheetStyle", QStringLiteral("默认样式"), Glyph::Style}});
    auto *icons = propertyPage(QStringLiteral("图标"));
    buildInlineIcons(icons);
    auto *content = propertyPage(QStringLiteral("备注"));
    buildInlineNotes(content);
    section(content, QStringLiteral("其他属性"), "nodeContentSummary", {});
    section(content, QStringLiteral("标签与批注"), "nodeTagsSummary",
            {{"editNodeTags", QStringLiteral("编辑标签"), Glyph::Tag},
             {"editComments", QStringLiteral("查看批注"), Glyph::Comment}});
    auto *tasks = propertyPage(QStringLiteral("任务"));
    auto *editPropertyTask = new QAction(QStringLiteral("编辑属性栏任务"), this);
    editPropertyTask->setObjectName("editPropertyTask");
    connect(editPropertyTask, &QAction::triggered, this,
            [this]
            {
                if (const auto *task = selectedPropertyTask())
                {
                    editTask(task->id);
                }
            });
    section(tasks, QStringLiteral("所选任务"), "nodeTaskSummary",
            {{"linkSelectedTask", QStringLiteral("设为任务"), Glyph::Task},
             {"editPropertyTask", QStringLiteral("编辑任务"), Glyph::TaskEdit}});
    propertyDock->setWidget(property);
    addDockWidget(Qt::RightDockWidgetArea, propertyDock);
    auto *toggleProperty = propertyDock->toggleViewAction();
    toggleProperty->setObjectName("toggleProperties");
    auto *outlineDock = findChild<QDockWidget *>("outlineDock");
    outlineDock->toggleViewAction()->setObjectName("toggleOutline");
    auto *taskDock = findChild<QDockWidget *>("taskDock");
    taskDock->toggleViewAction()->setObjectName("toggleTasks");
    auto *view = page(QStringLiteral("视图"));
    group(view, QStringLiteral("画布"),
          {{"fitTopic", QStringLiteral("适应"), Glyph::Fit},
           {"locateTopic", QStringLiteral("定位"), Glyph::Locate},
           {"zoomIn", QStringLiteral("放大"), Glyph::ZoomIn},
           {"zoomOut", QStringLiteral("缩小"), Glyph::ZoomOut}});
    group(view, QStringLiteral("面板"),
          {{"toggleOutline", QStringLiteral("大纲"), Glyph::Outline},
           {"toggleProperties", QStringLiteral("属性"), Glyph::Panel},
           {"toggleTasks", QStringLiteral("任务表"), Glyph::Table},
           {"checkProject", QStringLiteral("检查"), Glyph::Check}});
    group(view, QStringLiteral("学习"),
          {{"showReviewCards", QStringLiteral("复习"), Glyph::Review},
           {"managePresentation", QStringLiteral("讲解"), Glyph::Presentation}});
    auto *flow = page(QStringLiteral("流程"));
    group(flow, QStringLiteral("流程图"),
          {{"addFlowNode", QStringLiteral("新节点"), Glyph::Add},
           {"editFlowNode", QStringLiteral("节点属性"), Glyph::FlowProperties},
           {"editFlowEdges", QStringLiteral("有向连线"), Glyph::Edge},
           {"layoutFlow", QStringLiteral("自动布局"), Glyph::Flow},
           {"flowSnap", QStringLiteral("网格吸附"), Glyph::Grid}});
    auto *gantt = page(QStringLiteral("任务"));
    group(gantt, QStringLiteral("甘特图"),
          {{"newTask", QStringLiteral("新建任务"), Glyph::NewTask},
           {"editTaskProperties", QStringLiteral("任务属性"), Glyph::TaskEdit},
           {"toggleTasks", QStringLiteral("任务表"), Glyph::Table},
           {"checkProject", QStringLiteral("检查"), Glyph::Check}});
    auto *creation = page(QStringLiteral("创作"));
    group(creation, QStringLiteral("辅助创作"),
          {{"showAiWorkspace", QStringLiteral("AI创作"), Glyph::AI},
           {"manageDrafts", QStringLiteral("文字稿"), Glyph::Draft},
           {"exportSheet", QStringLiteral("导出"), Glyph::Export}});
    connect(m_centralStack, &QStackedWidget::currentChanged, this,
            [this] { updateEditorChrome(); });

    auto *sheetBar = findChild<QToolBar *>("sheetToolbar");
    removeToolBar(sheetBar);
    addToolBar(Qt::BottomToolBarArea, sheetBar);
    sheetBar->show();
    sheetBar->setFloatable(false);
    sheetBar->setIconSize(QSize(18, 18));
    sheetBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto *create = findChild<QAction *>("createSheet");
    create->setIcon(chromeIcon(Glyph::Sheet));
    create->setIconText(QStringLiteral("工作表"));
    m_sheetSelector->setMinimumContentsLength(12);
    m_sheetSelector->setMaximumWidth(300);
    auto *mode = new QLabel(sheetBar);
    mode->setObjectName("workspaceMode");
    mode->setMargin(8);
    sheetBar->addSeparator();
    sheetBar->addWidget(mode);
    auto *zoom = new QWidget(statusBar());
    zoom->setObjectName("canvasZoomControls");
    auto *zoomLayout = new QHBoxLayout(zoom);
    zoomLayout->setContentsMargins(4, 0, 4, 0);
    zoomLayout->setSpacing(6);
    zoomLayout->addWidget(actionButton(findChild<QAction *>("fitTopic"), QStringLiteral("适应"),
                                       Glyph::Fit, zoom, true));
    auto *slider = new QSlider(Qt::Horizontal, zoom);
    slider->setObjectName("canvasZoomSlider");
    slider->setAccessibleName(QStringLiteral("画布缩放"));
    slider->setFixedWidth(108);
    slider->setMinimumHeight(28);
    zoomLayout->addWidget(slider);
    auto *scale = new QLabel(zoom);
    scale->setObjectName("canvasZoomValue");
    scale->setMinimumWidth(66);
    zoomLayout->addWidget(scale);
    auto *exitFocus = new QPushButton(QStringLiteral("退出专注"), statusBar());
    exitFocus->setObjectName("exitBranchFocus");
    exitFocus->setToolTip(QStringLiteral("退出分支专注（Esc）并返回原来的视口"));
    exitFocus->hide();
    statusBar()->addPermanentWidget(exitFocus);
    connect(exitFocus, &QPushButton::clicked, this, &MainWindow::exitBranchFocus);
    statusBar()->addPermanentWidget(zoom);
    connect(slider, &QSlider::valueChanged, this,
            [this](int value)
            {
                if (m_centralStack->currentIndex() == 1)
                {
                    if (auto *gantt = qobject_cast<GanttView *>(m_ganttPage))
                        gantt->setPixelsPerDay(value);
                    updateEditorChrome();
                }
                else
                    setCanvasZoom(value / 100.0);
            });
    resizeDocks({outlineDock, propertyDock}, {220, 284}, Qt::Horizontal);
    for (auto *dock : findChildren<QDockWidget *>())
        installDockTitle(dock);
    // 按实际字体与分组内容留足高度，包含窄窗口横向滚动条，避免固定高度截断。
    int pageHeight = 0;
    for (int index = 0; index < tabs->count(); ++index)
        if (auto *scroll = qobject_cast<QScrollArea *>(tabs->widget(index)))
        {
            scroll->widget()->ensurePolished();
            pageHeight = qMax(pageHeight, scroll->widget()->sizeHint().height());
        }
    tabs->setMinimumHeight(pageHeight + tabs->tabBar()->sizeHint().height() + 20);
    QList<QToolButton *> quick;
    const ToolSpec fileTools[] = {{"newProject", QStringLiteral("新建"), Glyph::File},
                                  {"openProject", QStringLiteral("打开"), Glyph::Open},
                                  {"saveProject", QStringLiteral("保存"), Glyph::Save}};
    for (const auto &spec : fileTools)
    {
        quick.append(actionButton(findChild<QAction *>(spec.action), spec.label, spec.icon,
                                  menuBar(), true));
    }
    auto *strip = new CommandSearch(
        menuBar(), commandMenus.first()->menuAction(), account, findCommand, quick,
        [this, tabs, commandMenus]
        { return availableCommands(tabs, commandMenus, m_recentMenu, m_homeVisible); });
    for (auto *button : tabs->findChildren<QToolButton *>())
        if (auto *action = button->defaultAction())
            connect(action, &QAction::changed, strip, &CommandSearch::requestRefresh,
                    Qt::UniqueConnection);
    connect(m_centralStack, &QStackedWidget::currentChanged, strip, &CommandSearch::requestRefresh);
    connect(tabs, &QTabWidget::currentChanged, strip, &CommandSearch::requestRefresh);
    resizeEditorChrome();
}

const Task *MainWindow::selectedPropertyTask() const
{
    if (m_homeVisible)
    {
        return nullptr;
    }
    const bool gantt = m_centralStack->currentIndex() == 1;
    const auto *tree = gantt ? nullptr : activeTreeSheet();
    for (const auto &task : m_doc->project().tasks)
    {
        if (gantt ? task.id == m_selectedTaskId
                  : tree && task.source && task.source->sheetId == tree->id &&
                        task.source->nodeId == m_selectedNodeId)
        {
            return &task;
        }
    }
    return nullptr;
}

void MainWindow::updateEditorChrome()
{
    auto *tabs = m_ribbonTabs;
    if (!tabs || m_chromeUpdating)
        return;
    const bool focused = m_branchFocus && !m_homeVisible && m_centralStack->currentIndex() == 0;
    if (auto *exitFocus = findChild<QPushButton *>("exitBranchFocus"))
        exitFocus->setVisible(focused);
    if (auto *action = findChild<QAction *>("exitBranchFocusAction"))
        action->setEnabled(focused);
    if (m_homeVisible)
    {
        for (const auto &entry : m_homeActionStates)
            if (entry.first)
                entry.first->setEnabled(false);
        updateInlineProperties();
        return;
    }
    const QScopedValueRollback<bool> updating(m_chromeUpdating, true);
    const bool gantt = m_centralStack->currentIndex() == 1;
    const TreeSheet *tree = activeTreeSheet();
    if (auto *action = findChild<QAction *>("focusBranch"))
        action->setEnabled(!gantt && tree && tree->nodes.contains(m_selectedNodeId));
    if (auto *action = findChild<QAction *>("managePresentation"))
        action->setEnabled(tree != nullptr && !gantt);
    const FlowSheet *flow = activeFlowSheet();
    const QString mode = gantt                              ? QStringLiteral("甘特图")
                         : flow                             ? QStringLiteral("流程图")
                         : tree && tree->kind == "fishbone" ? QStringLiteral("鱼骨图")
                                                            : QStringLiteral("思维导图");
    const QString previousMode = tabs->property("mode").toString();
    const bool modeChanged = previousMode != mode;
    tabs->setProperty("mode", mode);
    tabs->setTabVisible(3, flow && !gantt);
    tabs->setTabVisible(4, gantt);
    if (modeChanged)
    {
        tabs->setCurrentIndex(gantt ? 4 : flow ? 3 : 0);
        auto *outline = findChild<QDockWidget *>("outlineDock");
        if (gantt)
        {
            m_restoreOutlineAfterGantt = !outline->isHidden() || m_restoreOutlineAfterNarrow;
            outline->hide();
        }
        else if (previousMode == QStringLiteral("甘特图") && m_restoreOutlineAfterGantt)
        {
            m_restoreOutlineAfterNarrow = m_narrowOutline;
            outline->setVisible(!m_narrowOutline);
        }
        outline->toggleViewAction()->setEnabled(!gantt);
    }
    if (auto *property = findChild<QTabWidget *>("propertyTabs"))
    {
        for (int index : {0, 1, 2})
        {
            property->setTabVisible(index, !gantt);
        }
        property->setTabVisible(3, gantt || !flow);
        if (modeChanged)
        {
            property->setCurrentIndex(gantt ? 3 : 0);
        }
        if (auto *link = property->findChild<QToolButton *>("chrome_linkSelectedTask"))
        {
            link->setVisible(!gantt && tree != nullptr);
        }
    }
    const auto text = [this](const char *name, const QString &value)
    {
        if (auto *label = findChild<QLabel *>(name))
            label->setText(value);
    };
    text("workspaceMode", mode);
    for (const char *name : {"fitTopic", "locateTopic", "zoomIn", "zoomOut"})
        if (auto *action = findChild<QAction *>(name))
            action->setEnabled(!gantt);
    const auto *node = selectedCanvasNode();
    const auto *task = selectedPropertyTask();
    for (auto *action : {m_propertiesAction, m_styleAction, m_tagsAction})
    {
        action->setEnabled(node != nullptr);
    }
    m_openLinkAction->setEnabled(node && node->link.has_value());
    const auto enable = [this](const char *name, bool enabled)
    {
        if (auto *action = findChild<QAction *>(name))
        {
            action->setEnabled(enabled);
        }
    };
    enable("editComments", node != nullptr);
    enable("editFlowNode", node && flow);
    enable("editSheetStyle", !gantt && (tree || flow));
    enable("linkSelectedTask", node && tree);
    enable("addReviewCard", node && tree);
    const auto preview = [](const QString &value)
    { return value.size() > 140 ? value.left(140) + QStringLiteral("…") : value; };
    if (auto *title = findChild<QLabel *>("propertySelection"))
    {
        const QString selection =
            gantt ? task ? task->title : QStringLiteral("选择一个任务")
            : m_multiSelection.size() > 1
                ? QStringLiteral("已选 %1 个主题 · 样式可批量修改").arg(m_multiSelection.size())
            : node ? node->title
                   : QStringLiteral("选择一个主题");
        title->setText(selection);
        title->setToolTip(Qt::convertFromPlainText(selection));
    }
    if (node && !gantt)
    {
        const NodeStyle resolved = NodeItem::resolvedStyle(
            tree ? tree->defaultNodeStyle : flow->defaultNodeStyle, node->style);
        text("nodeStyleSummary",
             QStringLiteral("%1 · %2px%3\n%4 / %5")
                 .arg(resolved.fontFamily == "system" ? QStringLiteral("系统字体")
                                                      : resolved.fontFamily)
                 .arg(resolved.fontSize)
                 .arg(resolved.bold ? QStringLiteral(" · 加粗") : QString())
                 .arg(StyleChoices::colorName(resolved.fill),
                      StyleChoices::colorName(resolved.color)));
        text("nodeContentSummary",
             preview(node->note.isEmpty() ? QStringLiteral("尚无备注") : node->note) +
                 QStringLiteral("\n") + preview(node->link.value_or(QStringLiteral("尚无链接"))));
        text("nodeTagsSummary", node->tags.isEmpty()
                                    ? QStringLiteral("尚无标签")
                                    : preview(node->tags.join(QStringLiteral(" · "))));
    }
    else
    {
        text("nodeStyleSummary", QStringLiteral("选中主题后编辑形状、字体与颜色"));
        text("nodeContentSummary", QStringLiteral("选中主题后查看图标、备注与链接"));
        text("nodeTagsSummary", QStringLiteral("选中主题后查看标签与批注"));
    }
    text("sheetStyleSummary",
         flow ? QStringLiteral("未覆盖的颜色和字体使用本表默认值，形状默认随节点类型")
              : QStringLiteral("局部样式优先，未覆盖字段使用本表默认值"));
    text("nodeTaskSummary",
         task ? QStringLiteral("%1\n%2 · %3%")
                    .arg(preview(task->title), task->startDate && task->endDate
                                                   ? task->startDate->toString("yyyy-MM-dd") +
                                                         QStringLiteral(" — ") +
                                                         task->endDate->toString("yyyy-MM-dd")
                                                   : QStringLiteral("未排期"))
                    .arg(task->progress)
         : gantt ? QStringLiteral("从任务表或甘特图选择一个任务")
         : node  ? QStringLiteral("当前主题可设为任务")
                 : QStringLiteral("选中导图或鱼骨主题后可设为任务"));
    if (auto *edit = findChild<QAction *>("editPropertyTask"))
    {
        edit->setEnabled(task != nullptr);
    }
    if (auto *edit = findChild<QAction *>("editTaskProperties"))
    {
        const auto &tasks = m_doc->project().tasks;
        edit->setEnabled(std::any_of(tasks.cbegin(), tasks.cend(), [this](const Task &value)
                                     { return value.id == m_selectedTaskId; }));
    }
    updateInlineProperties();
    auto *slider = findChild<QSlider *>("canvasZoomSlider");
    if (slider)
    {
        const QSignalBlocker blocker(slider);
        if (auto *view = gantt ? qobject_cast<GanttView *>(m_ganttPage) : nullptr)
        {
            slider->setRange(8, 120);
            slider->setValue(view->pixelsPerDay());
            text("canvasZoomValue", QStringLiteral("%1px/天").arg(view->pixelsPerDay()));
        }
        else
        {
            slider->setRange(25, 200);
            slider->setValue(qRound(m_view->transform().m11() * 100));
            text("canvasZoomValue", QStringLiteral("%1%").arg(slider->value()));
        }
        slider->setEnabled(!gantt || qobject_cast<GanttView *>(m_ganttPage));
    }
}

void MainWindow::resizeEditorChrome()
{
    if (m_homeVisible)
        return;
    auto *dock = findChild<QDockWidget *>("propertyDock");
    if (!dock)
        return;
    const bool compact = width() < 1400;
    const bool narrowOutline = width() < 880;
    if (narrowOutline != m_narrowOutline)
    {
        m_narrowOutline = narrowOutline;
        auto *outline = findChild<QDockWidget *>("outlineDock");
        if (outline && !outline->isFloating() && outline->toggleViewAction()->isEnabled())
        {
            if (narrowOutline)
            {
                m_restoreOutlineAfterNarrow = !outline->isHidden();
                outline->hide();
            }
            else if (m_restoreOutlineAfterNarrow)
            {
                outline->show();
                m_restoreOutlineAfterNarrow = false;
            }
        }
    }
    if (compact != m_compactChrome)
    {
        m_compactChrome = compact;
        if (compact)
        {
            m_restorePropertyDock = !dock->isHidden();
            dock->hide();
        }
        else if (m_restorePropertyDock)
        {
            m_restorePropertyDock = false;
            dock->show();
        }
    }
    auto *tabs = m_ribbonTabs;
    auto *zoom = findChild<QWidget *>("canvasZoomControls");
    if (zoom)
        zoom->show();
    const bool narrow = width() < kNarrowRibbonWidth;
    const bool iconOnly = narrow || (tabs && tabs->property("preferCompact").toBool());
    if (zoom && tabs &&
        (!tabs->property("iconOnly").isValid() || tabs->property("iconOnly").toBool() != iconOnly))
    {
        tabs->setProperty("iconOnly", iconOnly);
        int tallestButton = 0;
        for (int i = 0; i < tabs->count(); ++i)
        {
            auto *page = qobject_cast<QScrollArea *>(tabs->widget(i));
            page->widget()->layout()->setSpacing(iconOnly ? 3 : 8);
            for (auto *box : page->findChildren<QFrame *>())
                if (box->property("ribbonGroup").toBool())
                    box->layout()->setContentsMargins(iconOnly ? 4 : 8, 2, iconOnly ? 4 : 8, 0);
            page->setHorizontalScrollBarPolicy(iconOnly ? Qt::ScrollBarAlwaysOff
                                                        : Qt::ScrollBarAsNeeded);
            for (auto *caption : page->findChildren<QLabel *>("ribbonGroupCaption"))
                caption->setVisible(!iconOnly);
            for (auto *button : page->findChildren<QToolButton *>())
            {
                button->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly
                                                    : Qt::ToolButtonTextUnderIcon);
                tallestButton = std::max(tallestButton, button->sizeHint().height());
            }
        }
        if (iconOnly)
            tabs->setFixedHeight(tabs->tabBar()->sizeHint().height() + tallestButton + 12);
        else
        {
            tabs->setMaximumHeight(QWIDGETSIZE_MAX);
            tabs->setMinimumHeight(kFullRibbonMinimumHeight);
        }
    }
    if (zoom && zoom->property("narrow") != QVariant(narrow))
    {
        zoom->setProperty("narrow", narrow);
        findChild<QToolButton *>("ribbonMore")
            ->setToolButtonStyle(narrow ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
        findChild<QSlider *>("canvasZoomSlider")->setFixedWidth(narrow ? 68 : 108);
        zoom->findChild<QToolButton *>("chrome_fitTopic")
            ->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    if (tabs)
    {
        QTimer::singleShot(0, tabs, [tabs] { fitRibbonGroups(tabs); });
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    resizeEditorChrome();
}
} // namespace lingya
