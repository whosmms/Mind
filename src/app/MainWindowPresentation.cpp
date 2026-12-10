#include "app/MainWindow.h"
#include "commands/PresentationCommands.h"
#include "document/ProjectDocument.h"
#include "features/PresentationController.h"
#include "graphics/CanvasMotion.h"
#include "graphics/NodeItem.h"
#include "ui/PresentationPlayer.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUuid>
#include <QVBoxLayout>
#include <QWindow>
#include <functional>

namespace lingya
{
namespace
{
// 投影中只绘制独立画布快照，避免把编辑器的选框与交互控件带过去。
class ProjectionPicture : public QGraphicsItem
{
  public:
    explicit ProjectionPicture(ExportService::Snapshot snapshot) : m_snapshot(std::move(snapshot))
    {
    }

    QRectF boundingRect() const override
    {
        return m_snapshot.bounds;
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        painter->drawPicture(QPointF{}, m_snapshot.picture);
    }

  private:
    ExportService::Snapshot m_snapshot;
};

QGraphicsView *presentationView(QGraphicsScene *scene, QWidget *parent, const char *name)
{
    auto *view = new QGraphicsView(scene, parent);
    view->setObjectName(name);
    view->setInteractive(false);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setRenderHint(QPainter::Antialiasing);
    return view;
}

void placePresentationWindow(QWidget &window, QScreen *screen)
{
    window.winId();
    window.windowHandle()->setScreen(screen);
    window.setGeometry(screen->geometry());
}
} // namespace
void MainWindow::managePresentation()
{
    const auto *active = activeTreeSheet();
    if (!active || m_homeVisible)
    {
        statusBar()->showMessage(QStringLiteral("请在导图或鱼骨图中建立讲解路线"), 5000);
        return;
    }
    const TreeSheet tree = *active;
    QDialog dialog(this);
    dialog.setObjectName("presentationRoutes");
    dialog.setWindowTitle(QStringLiteral("分支讲解"));
    dialog.resize(780, 620);
    auto *column = new QVBoxLayout(&dialog);
    auto *routeCombo = new QComboBox(&dialog);
    routeCombo->setObjectName("presentationRouteChoice");
    routeCombo->addItem(QStringLiteral("新建：根主题与一级分支"));
    QVector<PresentationRoute> saved;
    for (const auto &route : m_doc->project().routes)
        if (route.sheetId == tree.id)
        {
            saved.append(route);
            routeCombo->addItem(route.title, route.id);
        }
    column->addWidget(routeCombo);
    auto *title = new QLineEdit(&dialog);
    title->setObjectName("presentationTitle");
    column->addWidget(title);
    auto *steps = new QListWidget(&dialog);
    steps->setObjectName("presentationSteps");
    column->addWidget(steps, 1);
    auto *row = new QHBoxLayout;
    auto *nodeChoice = new QComboBox(&dialog);
    nodeChoice->setObjectName("presentationNodeChoice");
    for (auto it = m_nodeItems.cbegin(); it != m_nodeItems.cend(); ++it)
        nodeChoice->addItem(tree.nodes.value(it.key()).title, it.key());
    row->addWidget(nodeChoice, 1);
    auto *add = new QPushButton(QStringLiteral("添加步骤"), &dialog);
    add->setObjectName("presentationAddStep");
    row->addWidget(add);
    auto *up = new QPushButton(QStringLiteral("上移"), &dialog),
         *down = new QPushButton(QStringLiteral("下移"), &dialog),
         *remove = new QPushButton(QStringLiteral("移除步骤"), &dialog);
    up->setObjectName("presentationStepUp");
    down->setObjectName("presentationStepDown");
    remove->setObjectName("presentationRemoveStep");
    row->addWidget(up);
    row->addWidget(down);
    row->addWidget(remove);
    column->addLayout(row);
    column->addWidget(
        new QLabel(QStringLiteral("讲解备注（单屏播放默认隐藏，双屏仅演讲者可见）"), &dialog));
    auto *note = new QPlainTextEdit(&dialog);
    note->setObjectName("presentationSpeakerNote");
    note->setMaximumHeight(125);
    column->addWidget(note);
    auto *info = new QLabel(&dialog);
    info->setWordWrap(true);
    info->setObjectName("presentationRouteInfo");
    column->addWidget(info);
    auto *outputRow = new QHBoxLayout;
    auto *output = new QComboBox(&dialog);
    output->setObjectName("presentationOutput");
    auto *outputLabel = new QLabel(QStringLiteral("播放方式"), &dialog);
    outputLabel->setBuddy(output);
    outputRow->addWidget(outputLabel);
    outputRow->addWidget(output, 1);
    column->addLayout(outputRow);
    QList<QScreen *> outputs;
    const auto chooseDisplays = [&]
    {
        auto *previous = outputs.value(output->currentIndex() - 1);
        outputs.clear();
        output->clear();
        output->addItem(QStringLiteral("单屏讲解"));
        const auto screens = QGuiApplication::screens();
        for (qsizetype index = 0; index < screens.size(); ++index)
        {
            auto *display = screens[index];
            if (display == dialog.screen())
                continue;
            outputs.append(display);
            output->addItem(
                QStringLiteral("双屏讲解 · 观众屏 %1（%2）").arg(index + 1).arg(display->name()));
        }
        output->setCurrentIndex(outputs.indexOf(previous) + 1);
        output->setEnabled(!outputs.isEmpty());
        output->setToolTip(
            outputs.isEmpty() ? QStringLiteral("连接并扩展第二块屏幕后可选择观众屏。") : QString());
    };
    connect(qGuiApp, &QGuiApplication::screenAdded, &dialog, chooseDisplays);
    connect(qGuiApp, &QGuiApplication::screenRemoved, &dialog, chooseDisplays);
    dialog.winId();
    connect(dialog.windowHandle(), &QWindow::screenChanged, &dialog, chooseDisplays);
    chooseDisplays();
    auto *actions = new QHBoxLayout;
    auto *save = new QPushButton(QStringLiteral("保存路线"), &dialog),
         *erase = new QPushButton(QStringLiteral("删除路线"), &dialog),
         *play = new QPushButton(QStringLiteral("开始讲解"), &dialog),
         *close = new QPushButton(QStringLiteral("关闭"), &dialog);
    save->setObjectName("savePresentationRoute");
    erase->setObjectName("deletePresentationRoute");
    play->setObjectName("playPresentation");
    play->setProperty("primary", true);
    actions->addWidget(save);
    actions->addWidget(erase);
    actions->addStretch();
    actions->addWidget(play);
    actions->addWidget(close);
    column->addLayout(actions);
    PresentationRoute route;
    int editing = -1;
    const auto refresh = [&]
    {
        const QSignalBlocker blocker(steps);
        steps->clear();
        for (const auto &step : route.steps)
            steps->addItem(tree.nodes.contains(step.nodeId)
                               ? tree.nodes.value(step.nodeId).title
                               : QStringLiteral("[已删除主题，播放时跳过]"));
        steps->setCurrentRow(route.steps.isEmpty() ? -1 : 0);
        editing = steps->currentRow();
        note->setPlainText(editing < 0 ? QString() : route.steps.at(editing).speakerNote);
        note->setEnabled(editing >= 0);
        erase->setEnabled(routeCombo->currentIndex() > 0);
    };
    const auto load = [&]
    {
        route = routeCombo->currentIndex() > 0 ? saved.at(routeCombo->currentIndex() - 1)
                                               : PresentationController::defaultRoute(tree);
        title->setText(route.title);
        refresh();
        info->clear();
    };
    connect(routeCombo, &QComboBox::currentIndexChanged, &dialog, load);
    connect(steps, &QListWidget::currentRowChanged, &dialog,
            [&](int index)
            {
                editing = index;
                const QSignalBlocker blocker(note);
                note->setPlainText(index < 0 ? QString() : route.steps.at(index).speakerNote);
                note->setEnabled(index >= 0);
            });
    connect(note, &QPlainTextEdit::textChanged, &dialog,
            [&]
            {
                if (editing >= 0 && editing < route.steps.size())
                    route.steps[editing].speakerNote = note->toPlainText();
            });
    connect(add, &QPushButton::clicked, &dialog,
            [&]
            {
                if (nodeChoice->currentIndex() < 0)
                    return;
                route.steps.append({QUuid::createUuid().toString(QUuid::WithoutBraces),
                                    nodeChoice->currentData().toString(),
                                    {}});
                refresh();
                steps->setCurrentRow(route.steps.size() - 1);
            });
    const auto move = [&](int offset)
    {
        const int current = steps->currentRow(), next = current + offset;
        if (current < 0 || next < 0 || next >= route.steps.size())
            return;
        route.steps.swapItemsAt(current, next);
        refresh();
        steps->setCurrentRow(next);
    };
    connect(up, &QPushButton::clicked, &dialog, [&] { move(-1); });
    connect(down, &QPushButton::clicked, &dialog, [&] { move(1); });
    connect(remove, &QPushButton::clicked, &dialog,
            [&]
            {
                if (steps->currentRow() < 0)
                    return;
                route.steps.removeAt(steps->currentRow());
                refresh();
            });
    connect(save, &QPushButton::clicked, &dialog,
            [&]
            {
                route.title = title->text().trimmed();
                const auto result = PresentationCommands(m_commands, m_doc).saveRoute(route);
                if (const auto *error = std::get_if<AppError>(&result))
                {
                    info->setText(error->message);
                    return;
                }
                if (routeCombo->currentIndex() == 0)
                {
                    saved.append(route);
                    routeCombo->addItem(route.title, route.id);
                    routeCombo->setCurrentIndex(saved.size());
                }
                else
                {
                    saved[routeCombo->currentIndex() - 1] = route;
                    routeCombo->setItemText(routeCombo->currentIndex(), route.title);
                }
                info->setText(QStringLiteral("已保存；可在编辑器撤回"));
            });
    connect(erase, &QPushButton::clicked, &dialog,
            [&]
            {
                const auto result = PresentationCommands(m_commands, m_doc).removeRoute(route.id);
                if (const auto *error = std::get_if<AppError>(&result))
                {
                    info->setText(error->message);
                    return;
                }
                const int index = routeCombo->currentIndex();
                saved.removeAt(index - 1);
                {
                    const QSignalBlocker blocker(routeCombo);
                    routeCombo->removeItem(index);
                    routeCombo->setCurrentIndex(0);
                }
                load();
                info->setText(QStringLiteral("路线已删除，可撤回"));
            });
    connect(play, &QPushButton::clicked, &dialog,
            [&]
            {
                route.title = title->text();
                PresentationController probe;
                const auto result = probe.start(tree, route);
                if (const auto *error = std::get_if<AppError>(&result))
                {
                    info->setText(error->message);
                    return;
                }
                playPresentation(route, outputs.value(output->currentIndex() - 1));
            });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    load();
    dialog.exec();
}

void MainWindow::playPresentation(const PresentationRoute &route, QScreen *audienceScreen)
{
    const auto *active = activeTreeSheet();
    if (!active)
        return;
    const TreeSheet tree = *active;
    auto *presenterScreen = screen();
    if (const auto *modal = QApplication::activeModalWidget())
        presenterScreen = modal->screen();
    const bool dual = audienceScreen != nullptr;
    if (dual && (!presenterScreen || presenterScreen == audienceScreen ||
                 !QGuiApplication::screens().contains(audienceScreen)))
    {
        statusBar()->showMessage(QStringLiteral("请重新选择独立的观众屏。"), 8000);
        return;
    }
    PresentationController controller;
    const auto started = controller.start(tree, route);
    if (const auto *error = std::get_if<AppError>(&started))
    {
        statusBar()->showMessage(error->message, 8000);
        return;
    }
    const auto selected = m_selectedNodeId;
    const auto selectedImage = m_selectedImageId;
    const auto multiSelection = m_multiSelection;
    const auto selectedTask = m_selectedTaskId;
    const auto transform = m_view->transform();
    const int h = m_view->horizontalScrollBar()->value(), v = m_view->verticalScrollBar()->value();
    const auto tag = m_tagFilter->currentData();
    const auto unfiltered = m_unfilteredCollapsed;
    const bool filterActive = m_filterWasActive;
    QSet<ID> expanded;
    for (QTreeWidgetItemIterator it(m_outline); *it; ++it)
        if ((*it)->isExpanded())
            expanded.insert((*it)->data(0, Qt::UserRole).toString());
    const int outlineH = m_outline->horizontalScrollBar()->value(),
              outlineV = m_outline->verticalScrollBar()->value();
    const auto restore = qScopeGuard(
        [&]
        {
            m_selectedNodeId = selected;
            m_selectedImageId = selectedImage;
            m_multiSelection = multiSelection;
            m_selectedTaskId = selectedTask;
            m_unfilteredCollapsed = unfiltered;
            m_filterWasActive = filterActive;
            {
                const QSignalBlocker blocker(m_tagFilter);
                m_tagFilter->setCurrentIndex(tag.isValid() ? m_tagFilter->findData(tag) : 0);
            }
            rebuildOutline();
            rebuildCanvas();
            {
                const QSignalBlocker blocker(m_outline);
                for (QTreeWidgetItemIterator it(m_outline); *it; ++it)
                    (*it)->setExpanded(expanded.contains((*it)->data(0, Qt::UserRole).toString()));
            }
            m_view->setTransform(transform);
            m_view->horizontalScrollBar()->setValue(h);
            m_view->verticalScrollBar()->setValue(v);
            m_outline->horizontalScrollBar()->setValue(outlineH);
            m_outline->verticalScrollBar()->setValue(outlineV);
        });
    bool interrupted = false;
    QGraphicsScene projection;
    QDialog audience(this, Qt::Window | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    QGraphicsView *audienceView = nullptr;
    if (dual)
    {
        audience.setObjectName("presentationAudience");
        audience.setWindowTitle(QStringLiteral("观众屏 · 灵芽思维"));
        audience.setAttribute(Qt::WA_ShowWithoutActivating);
        auto *layout = new QVBoxLayout(&audience);
        layout->setContentsMargins(0, 0, 0, 0);
        audienceView = presentationView(&projection, &audience, "presentationAudienceCanvas");
        audienceView->setFrameShape(QFrame::NoFrame);
        audienceView->setBackgroundBrush(Qt::white);
        layout->addWidget(audienceView);
    }
    PresentationPlayer player(this);
    player.setObjectName("presentationPlayer");
    player.setWindowTitle(dual ? QStringLiteral("演讲者视图 · ") + route.title : route.title);
    player.setWindowFlag(Qt::Window);
    auto *column = new QVBoxLayout(&player);
    auto *header = new QLabel(route.title, &player);
    header->setTextFormat(Qt::PlainText);
    header->setObjectName("presentationHeading");
    header->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    header->setToolTip(route.title);
    auto *steps = new QComboBox(&player);
    steps->setObjectName("presentationStepDirectory");
    steps->setAccessibleName(QStringLiteral("讲解步骤目录"));
    steps->setToolTip(QStringLiteral("选择要跳转的主题，Home 回到第一步，End 跳到最后一步"));
    steps->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    steps->setMinimumContentsLength(12);
    steps->setMaximumWidth(320);
    steps->setMaxVisibleItems(12);
    for (const auto &entry : controller.steps())
    {
        const QString title = tree.nodes.value(entry.nodeId).title.simplified();
        steps->addItem(QStringLiteral("%1 · %2").arg(steps->count() + 1).arg(title));
        steps->setItemData(steps->count() - 1, title, Qt::ToolTipRole);
    }
    auto *headingRow = new QHBoxLayout;
    headingRow->addWidget(header, 1);
    headingRow->addWidget(steps);
    column->addLayout(headingRow);
    auto *view = presentationView(&projection, &player, "presentationCanvas");
    column->addWidget(view, 1);
    auto *note = new QLabel(&player);
    note->setObjectName("presentationVisibleNote");
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    auto *noteScroll = new QScrollArea(&player);
    noteScroll->setObjectName("presentationNoteScroll");
    noteScroll->setFrameShape(QFrame::NoFrame);
    noteScroll->setWidgetResizable(true);
    noteScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    noteScroll->setMinimumHeight(dual ? 100 : 60);
    // 单屏放映时，备注最多占屏高的五分之一，长备注在面板内滚动，留出画布空间。
    const int sharedNoteHeight =
        presenterScreen ? qBound(60, presenterScreen->geometry().height() / 5, 160) : 160;
    noteScroll->setMaximumHeight(dual ? 220 : sharedNoteHeight);
    note->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    note->setMargin(10);
    note->setStyleSheet(QStringLiteral("font-size:18px;"));
    noteScroll->setWidget(note);
    noteScroll->hide();
    column->addWidget(noteScroll);
    QLabel *following = nullptr;
    QLabel *thumbnail = nullptr;
    if (dual)
    {
        following = new QLabel(&player);
        following->setObjectName("presentationFollowing");
        following->setTextFormat(Qt::PlainText);
        following->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *upNext = new QHBoxLayout;
        thumbnail = new QLabel(&player);
        thumbnail->setObjectName("presentationNextThumbnail");
        thumbnail->setFixedSize(180, 84);
        upNext->addWidget(thumbnail);
        upNext->addWidget(following, 1);
        column->addLayout(upNext);
    }
    auto *previous = new QPushButton(QStringLiteral("← 上一步"), &player),
         *next = new QPushButton(QStringLiteral("下一步 →"), &player),
         *pause = new QPushButton(QStringLiteral("暂停计时"), &player),
         *exit = new QPushButton(QStringLiteral("退出 Esc"), &player);
    previous->setObjectName("presentationPrevious");
    next->setObjectName("presentationNext");
    previous->setAutoDefault(false);
    next->setDefault(true);
    next->setProperty("primary", true);
    pause->setAutoDefault(false);
    exit->setAutoDefault(false);
    pause->setObjectName("presentationPause");
    auto *showNote = new QCheckBox(
        dual ? QStringLiteral("显示私有备注") : QStringLiteral("显示备注（观众可见）"), &player);
    showNote->setObjectName("presentationShowNote");
    showNote->setChecked(dual);
    noteScroll->setVisible(dual);
    auto *time = new QLabel(QStringLiteral("00:00"), &player);
    time->setObjectName("presentationTime");
    time->setStyleSheet(QStringLiteral("font-size:24px;font-weight:600;"));
    time->setAccessibleName(QStringLiteral("讲解用时"));
    auto *navigation = new QHBoxLayout;
    navigation->addWidget(previous);
    navigation->addWidget(next);
    navigation->addWidget(pause);
    auto *options = new QHBoxLayout;
    options->addWidget(showNote);
    options->addStretch();
    options->addWidget(time);
    options->addWidget(exit);
    auto *controls = new QBoxLayout(QBoxLayout::LeftToRight);
    controls->addLayout(navigation);
    controls->addLayout(options, 1);
    column->addLayout(controls);
    // 用当前主题的真实按钮宽度决定是否换行，避免小屏全屏时底部控件撑宽窗口。
    player.ensurePolished();
    const auto margins = column->contentsMargins();
    if (presenterScreen && controls->sizeHint().width() + margins.left() + margins.right() >
                               presenterScreen->geometry().width())
        controls->setDirection(QBoxLayout::TopToBottom);
    const auto update = [&]
    {
        const auto step = controller.current();
        selectNode(step.nodeId);
        m_motion->settle();
        QRectF bounds;
        for (auto it = m_nodeItems.cbegin(); it != m_nodeItems.cend(); ++it)
        {
            it.value()->setOpacity(it.key() == step.nodeId ? 1.0 : 0.29);
            ID id = it.key();
            while (tree.nodes.contains(id))
            {
                if (id == step.nodeId)
                {
                    bounds = bounds.united(it.value()->sceneBoundingRect());
                    break;
                }
                const auto parent = tree.nodes.value(id).parentId;
                if (!parent)
                    break;
                id = *parent;
            }
        }
        const auto focus = bounds.adjusted(-70, -70, 70, 70);
        {
            auto snapshot = captureCanvas();
            projection.clear();
            projection.setSceneRect(snapshot.bounds.united(focus));
            projection.addItem(new ProjectionPicture(std::move(snapshot)));
            if (auto *current = m_nodeItems.value(step.nodeId))
            {
                auto *ring = projection.addPath(current->mapToScene(current->shape()),
                                                QPen(QColor("#27896E"), 3));
                ring->setZValue(2);
            }
        }
        if (audienceView)
        {
            const auto nextStep = controller.following();
            thumbnail->clear();
            if (nextStep && tree.nodes.contains(nextStep->nodeId))
            {
                const auto &node = tree.nodes.value(nextStep->nodeId);
                auto style = NodeItem::resolvedStyle(tree.defaultNodeStyle, node.style);
                NodeItem preview(
                    NodeItem::displayTitle(node),
                    NodeItem::styledFont(QFont(QStringLiteral("Microsoft YaHei")), style), nullptr,
                    node.iconId.value_or(QString{}), style, node.imagePng);
                QPixmap picture(thumbnail->size());
                picture.fill(Qt::transparent);
                QPainter painter(&picture);
                const auto box = preview.boundingRect();
                const auto ratio = qMin((picture.width() - 8) / box.width(),
                                        (picture.height() - 8) / box.height());
                painter.translate(picture.width() / 2., picture.height() / 2.);
                painter.scale(ratio, ratio);
                preview.paintSnapshot(&painter);
                painter.end();
                thumbnail->setPixmap(picture);
            }
            following->setText(
                nextStep
                    ? QStringLiteral("下一步  ·  %1").arg(tree.nodes.value(nextStep->nodeId).title)
                    : QStringLiteral("已到最后一步"));
        }
        player.moveCamera(view, audienceView, focus);
        header->setText(
            QStringLiteral("%1  ·  %2 / %3%4")
                .arg(route.title)
                .arg(controller.index() + 1)
                .arg(controller.count())
                .arg(controller.skipped()
                         ? QStringLiteral("（跳过%1个已删除步骤）").arg(controller.skipped())
                         : QString()));
        steps->setCurrentIndex(controller.index());
        note->setText(step.speakerNote);
        note->setMinimumHeight(0);
        note->setMinimumHeight(
            qMax(0, note->heightForWidth(qMax(40, noteScroll->viewport()->width()))));
        previous->setEnabled(controller.index() > 0);
        next->setEnabled(controller.index() + 1 < controller.count());
    };
    const auto goNext = [&]
    {
        if (controller.next())
            update();
    };
    const auto goPrevious = [&]
    {
        if (controller.previous())
            update();
    };
    const auto togglePause = [&]
    {
        controller.setPaused(!controller.paused());
        pause->setText(controller.paused() ? QStringLiteral("继续计时")
                                           : QStringLiteral("暂停计时"));
    };
    connect(next, &QPushButton::clicked, &player, goNext);
    connect(previous, &QPushButton::clicked, &player, goPrevious);
    connect(steps, &QComboBox::activated, &player,
            [&](int index)
            {
                if (controller.goToStep(index))
                    update();
            });
    connect(pause, &QPushButton::clicked, &player, togglePause);
    connect(exit, &QPushButton::clicked, &player, &QDialog::reject);
    connect(showNote, &QCheckBox::toggled, &player,
            [&](bool visible)
            {
                noteScroll->setVisible(visible);
                QTimer::singleShot(0, &player, update);
            });
    player.keyAction = [&](int key)
    {
        if (key == Qt::Key_Right)
            goNext();
        else if (key == Qt::Key_Left)
            goPrevious();
        else if (key == Qt::Key_Home || key == Qt::Key_End)
        {
            if (controller.goToStep(key == Qt::Key_Home ? 0 : controller.count() - 1))
                update();
        }
        else if (key == Qt::Key_Space)
            togglePause();
        else if (key == Qt::Key_Escape)
            player.reject();
    };
    player.installEventFilter(&player);
    for (auto *widget : player.findChildren<QWidget *>())
        widget->installEventFilter(&player);
    QTimer tick(&player);
    tick.setInterval(200);
    connect(&tick, &QTimer::timeout, &player,
            [&]
            {
                const qint64 seconds = controller.elapsedMilliseconds() / 1000;
                time->setText(QStringLiteral("%1:%2")
                                  .arg(seconds / 60, 2, 10, QChar('0'))
                                  .arg(seconds % 60, 2, 10, QChar('0')));
            });
    tick.start();
    if (presenterScreen)
        placePresentationWindow(player, presenterScreen);
    if (dual)
    {
        placePresentationWindow(audience, audienceScreen);
        const auto stop = [&]
        {
            interrupted = true;
            audience.hide();
            player.reject();
        };
        connect(qGuiApp, &QGuiApplication::screenRemoved, &player,
                [&, stop](QScreen *removed)
                {
                    if (removed == presenterScreen || removed == audienceScreen)
                        stop();
                });
        const auto keepSeparate = [&, stop]
        {
            if (player.windowHandle()->screen() != presenterScreen ||
                audience.windowHandle()->screen() != audienceScreen)
                stop();
        };
        connect(player.windowHandle(), &QWindow::screenChanged, &player, keepSeparate);
        connect(audience.windowHandle(), &QWindow::screenChanged, &player, keepSeparate);
        connect(&audience, &QDialog::rejected, &player, &QDialog::reject);
        connect(&player, &QDialog::finished, &audience, &QWidget::hide);
        keepSeparate();
        if (!interrupted)
            audience.showFullScreen();
    }
    if (interrupted)
    {
        statusBar()->showMessage(QStringLiteral("无法分配两块独立屏幕，已结束双屏讲解。"), 8000);
        return;
    }
    player.showFullScreen();
    if (interrupted)
        return;
    update();
    QTimer::singleShot(0, &player, update);
    player.exec();
    if (interrupted)
        statusBar()->showMessage(QStringLiteral("显示器已变化，已结束双屏讲解。"), 8000);
}
} // namespace lingya
