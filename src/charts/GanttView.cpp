#include "charts/GanttView.h"
#include "graphics/CanvasImageItem.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsTextItem>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QStringList>
#include <QTextDocument>

namespace lingya {

namespace {

constexpr int kAxisHeight = 34;    // 时间轴高度（容纳月份+日号两行）
constexpr int kRowHeight = 28;
constexpr int kBarMargin = 4;
constexpr int kMilestoneRadius = 8;
constexpr int kArrowSize = 5;
constexpr int kUnscheduledHeight = 26;

// 统一规范§14 色值（与 resources/styles/light.qss 一致，不另造颜色）
QColor pageBackground() {
    return QColor(0xF6, 0xF8, 0xF5);  // 页面底色
}

QColor primaryColor() {
    return QColor(0x24, 0x7A, 0x62);  // 主色
}

QColor mintAccent() {
    return QColor(0xDD, 0xF2, 0xE7);  // 薄荷辅助（任务条填充）
}

QColor borderColor() {
    return QColor(0xDD, 0xE6, 0xDF);  // 边框
}

QColor textColor() {
    return QColor(0x24, 0x3A, 0x34);  // 主文字
}

QColor secondaryTextColor() {
    return QColor(0x63, 0x76, 0x6E);  // 次文字
}

qreal rowTop(int row) {
    return kAxisHeight + row * kRowHeight + kBarMargin;
}

qreal rowCenter(int row) {
    return kAxisHeight + row * kRowHeight + kRowHeight / 2.0;
}

const GanttBar* findBar(const QVector<GanttBar>& bars, const ID& taskId) {
    for (const GanttBar& bar : bars) {
        if (bar.taskId == taskId) {
            return &bar;
        }
    }
    return nullptr;
}

// FS 依赖：前置结束点 → 后继开始点右拐折线 + 箭头；中转竖线避开中间行任务条（L-020）
void addDependency(QGraphicsScene* scene, const QVector<GanttBar>& bars, const GanttBar& pred,
                   const GanttBar& succ, int pixelsPerDay) {
    const qreal x1 = pred.milestone ? pred.startX + pred.width / 2.0 + kMilestoneRadius
                                    : pred.startX + pred.width;
    const qreal y1 = rowCenter(pred.row);
    const qreal x2 =
        succ.milestone ? succ.startX + succ.width / 2.0 - kMilestoneRadius : succ.startX;
    const qreal y2 = rowCenter(succ.row);
    const int routeX = freeRouteX(bars, static_cast<int>((x1 + x2) / 2.0), pred.row, succ.row,
                                  pixelsPerDay);

    QPainterPath path;
    path.moveTo(x1, y1);
    if (routeX > x1 && routeX < x2 - kArrowSize)
    {
        path.lineTo(routeX, y1);
        path.lineTo(routeX, y2);
    }
    else
    {
        // 紧邻日期或中间行挡住折点时，沿行间空隙绕行，从左侧进入后继任务。
        const qreal sign = y2 > y1 ? 1.0 : -1.0;
        const qreal outY = y1 + sign * kRowHeight / 2.0;
        const qreal inY = y2 - sign * kRowHeight / 2.0;
        constexpr int gap = kArrowSize + 3;
        path.lineTo(x1 + gap, y1);
        path.lineTo(x1 + gap, outY);
        if (outY != inY)
        {
            path.lineTo(routeX, outY);
            path.lineTo(routeX, inY);
        }
        path.lineTo(x2 - gap, inY);
        path.lineTo(x2 - gap, y2);
    }
    path.lineTo(x2, y2);
    scene->addPath(path, QPen(primaryColor(), 1.0, Qt::DashLine));

    QPolygonF head;
    head << QPointF(x2, y2) << QPointF(x2 - kArrowSize, y2 - kArrowSize * 0.6)
         << QPointF(x2 - kArrowSize, y2 + kArrowSize * 0.6);
    scene->addPolygon(head, Qt::NoPen, QBrush(primaryColor()));
}

}  // namespace

GanttView::GanttView(QWidget* parent) : QGraphicsView(parent) {
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setScene(new QGraphicsScene(this));
    setRenderHint(QPainter::Antialiasing, true);
    setBackgroundBrush(pageBackground());
}

void GanttView::drawForeground(QPainter *painter, const QRectF &)
{
    const qreal top = mapToScene(viewport()->rect().topLeft()).y();
    if (top <= 0 || !m_rangeStart.isValid())
        return;
    // 复用场景里的原始日期轴；视口滚动只增加显示层，导出仍只有一份表头。
    const QRectF area = mapToScene(viewport()->rect()).boundingRect();
    const QRectF dest(area.left(), top, area.width(), kAxisHeight);
    painter->fillRect(dest, pageBackground());
    scene()->render(painter, dest, QRectF(area.left(), 0, area.width(), kAxisHeight),
                    Qt::IgnoreAspectRatio);
}

bool GanttView::isDateAxisAt(const QPoint &viewportPoint) const
{
    const qreal top = qMax(0.0, mapToScene(viewport()->rect().topLeft()).y());
    const qreal y = mapToScene(viewportPoint).y();
    return m_rangeStart.isValid() && y >= top && y < top + kAxisHeight;
}

void GanttView::setTasks(const QVector<Task>& tasks) {
    m_tasks = tasks;
    rebuild();
}

const QVector<Task>& GanttView::tasks() const {
    return m_tasks;
}

void GanttView::setPixelsPerDay(int pixelsPerDay) {
    m_pixelsPerDay = pixelsPerDay > 0 ? pixelsPerDay : GanttLayout::kDefaultPixelsPerDay;
    rebuild();
}

int GanttView::pixelsPerDay() const {
    return m_pixelsPerDay;
}

int GanttView::rowForTask(const ID& taskId) const {
    for (int row = 0; row < m_tasks.size(); ++row) {
        if (m_tasks.at(row).id == taskId) {
            return row;
        }
    }
    return -1;
}

qreal GanttView::monthLineTop(const QFont& monthFont) {
    // 月份标签是 QGraphicsTextItem（内部一个 QTextDocument，默认页边距 4px）。
    // 用同款文档量一次单行 "0000-00" 的高度，就是标签框的下沿；再留 1px 保证不压字。
    // 写死像素时字号一调大就穿字（乙 §54 反证：22 在 12pt 下直接穿），故按字体推导。
    constexpr qreal kLabelGap = 1.0;
    QTextDocument probe;
    probe.setDefaultFont(monthFont);
    probe.setPlainText(QStringLiteral("0000-00"));
    return probe.size().height() + kLabelGap;
}

void GanttView::rebuild() {
    QGraphicsScene* target = scene();
    // 重建会销毁全部图元：拖拽期间若数据被外部刷新（setTasks/撤销/另存），
    // 保留m_dragItem会成为野指针，下一次鼠标移动就会崩溃，故先复位拖拽状态。
    m_dragMode = DragMode::None;
    m_dragItem = nullptr;
    m_dragPreview = nullptr;
    m_dragTaskId.clear();
    target->clear();

    GanttLayout layout(m_pixelsPerDay);
    const GanttLayoutResult result = layout.compute(m_tasks);
    m_rangeStart = result.rangeStart;

    // 未排期任务：不画条，单独列在底部
    QStringList unscheduled;
    for (const Task& task : m_tasks) {
        const bool hasDates = task.startDate.has_value() && task.startDate->isValid() &&
                              task.endDate.has_value() && task.endDate->isValid();
        if (!hasDates) {
            unscheduled << task.title;
        }
    }

    const int rows = result.rowCount;
    const int unscheduledHeight = unscheduled.isEmpty() ? 0 : kUnscheduledHeight;
    const qreal sceneWidth = qMax(result.totalWidth, 1);
    const qreal sceneHeight = kAxisHeight + rows * kRowHeight + unscheduledHeight;
    target->setSceneRect(0, 0, sceneWidth, sceneHeight);

    // 时间轴刻度：每月边界画主线+年月，按天画浅色分隔线与日号
    if (result.rangeStart.isValid() && result.totalWidth > 0) {
        QFont dayFont;
        dayFont.setPixelSize(11);
        QFont monthFont;
        monthFont.setPointSize(10);
        monthFont.setBold(true);
        // 竖线起点跟着字体走：字号调大时自动下移，不会穿字（原先写死 22，乙 §54 反证 12pt 即穿）
        const qreal monthLineTopY = monthLineTop(monthFont);

        const int totalDays = result.totalWidth / m_pixelsPerDay;
        const auto today = result.rangeStart.daysTo(QDate::currentDate());
        // 月界标签避让：短区间跨月时两个 yyyy-MM 只隔一天，会压在一起（OBS-A-20261031-001）。
        // 记录上一个已画标签的右边界，与它会重叠时只画竖线不画字。
        qreal lastMonthLabelRight = -1.0e9;
        for (int i = 0; i < totalDays; ++i) {
            const QDate day = result.rangeStart.addDays(i);
            const qreal x = i * m_pixelsPerDay;
            if (day.dayOfWeek() >= Qt::Saturday)
            {
                auto *weekend = target->addRect(x, kAxisHeight, m_pixelsPerDay, rows * kRowHeight,
                                                Qt::NoPen, QBrush(mintAccent()));
                weekend->setOpacity(0.45);
                weekend->setZValue(-2);
            }
            const bool monthLabel = i == 0 || day.day() == 1;
            if (monthLabel)
            {
                const QString monthText = day.toString(QStringLiteral("yyyy-MM"));
                const qreal width = QFontMetricsF(monthFont).horizontalAdvance(monthText);
                // 月界网格从标题下沿起画：不穿字，且轴带内仍保留月份分界（P3 52.2）
                target->addLine(x, monthLineTopY, x, sceneHeight, QPen(primaryColor(), 1.0));
                if (x + 3 >= lastMonthLabelRight + 6)
                {
                    auto *label = target->addText(monthText, monthFont);
                    label->setDefaultTextColor(primaryColor());
                    label->setPos(x + 3, 0);
                    lastMonthLabelRight = x + 3 + width;
                }
            }
            if (m_pixelsPerDay >= 16 && (day.day() != 1 || i == today))
            {
                if (!monthLabel)
                    target->addLine(x, kAxisHeight - 4, x, sceneHeight, QPen(borderColor(), 0.6));
                auto *label = target->addText(
                    i == today ? QStringLiteral("今") : QString::number(day.day()), dayFont);
                label->setDefaultTextColor(i == today ? primaryColor() : secondaryTextColor());
                label->setPos(x + 2, kAxisHeight - 16);
                if (i == today)
                    label->setToolTip(QStringLiteral("今天"));
            }
        }
        if (today >= 0 && today < totalDays)
        {
            const qreal x = (today + 0.5) * m_pixelsPerDay;
            auto *line = target->addLine(x, kAxisHeight, x, kAxisHeight + rows * kRowHeight,
                                         QPen(primaryColor(), 1.5));
            line->setToolTip(QStringLiteral("今天"));
            line->setZValue(-1);
        }
    }

    const QPen stroke(primaryColor());
    QFont taskFont;
    taskFont.setPointSize(9);
    const QFontMetricsF taskMetrics(taskFont);
    const auto addLabel = [&](QGraphicsItem *barItem, const Task *task, qreal right, int row)
    {
        if (!task)
            return;
        auto *label = new QGraphicsSimpleTextItem(
            taskMetrics.elidedText(task->title, Qt::ElideRight, 200), barItem);
        label->setFont(taskFont);
        label->setBrush(textColor());
        label->setToolTip(task->title);
        label->setPos(right + 8, rowCenter(row) - label->boundingRect().height() / 2);
    };

    // 任务条 + 进度填充 + 里程碑
    for (const GanttBar& bar : result.bars) {
        if (!bar.hasDates) {
            continue;
        }
        const Task* task = nullptr;
        for (const Task& candidate : m_tasks) {
            if (candidate.id == bar.taskId) {
                task = &candidate;
                break;
            }
        }
        if (bar.milestone) {
            const qreal cx = bar.startX + bar.width / 2.0;
            const qreal cy = rowCenter(bar.row);
            QPolygonF diamond;
            diamond << QPointF(cx, cy - kMilestoneRadius) << QPointF(cx + kMilestoneRadius, cy)
                    << QPointF(cx, cy + kMilestoneRadius) << QPointF(cx - kMilestoneRadius, cy);
            auto* item = target->addPolygon(diamond, stroke, QBrush(primaryColor()));
            item->setData(kBarDataRole, bar.taskId);
            addLabel(item, task, cx + kMilestoneRadius, bar.row);
            continue;
        }

        const QRectF barRect(bar.startX, rowTop(bar.row), bar.width,
                             kRowHeight - 2 * kBarMargin);
        auto* item = target->addRect(barRect, stroke, QBrush(mintAccent()));
        item->setData(kBarDataRole, bar.taskId);

        const int progress = task != nullptr ? qBound(0, task->progress, 100) : 0;
        if (progress > 0) {
            // 填充作为任务条的子图元：①整体平移预览时随条一起移动，不会留在原地；
            // ②命中测试可从填充回溯到带任务ID的父图元，进度越满也能抓住条。
            // 子图元坐标相对父图元的pos（本类中恒为原点），故沿用与父矩形相同的绝对坐标
            const QRectF fillRect(barRect.x(), barRect.y(),
                                  barRect.width() * progress / 100.0, barRect.height());
            auto* fill = target->addRect(fillRect, Qt::NoPen, QBrush(primaryColor()));
            fill->setParentItem(item);
            fill->setPos(0.0, 0.0);
        }
        addLabel(item, task, barRect.right(), bar.row);
    }

    // FS 依赖连线：前置结束 → 后继开始
    for (const Task& task : m_tasks) {
        const GanttBar* successor = findBar(result.bars, task.id);
        if (successor == nullptr || !successor->hasDates) {
            continue;
        }
        for (const ID& predecessorId : task.predecessorIds) {
            const GanttBar* predecessor = findBar(result.bars, predecessorId);
            if (predecessor != nullptr && predecessor->hasDates) {
                addDependency(target, result.bars, *predecessor, *successor, m_pixelsPerDay);
            }
        }
    }

    // 未排期列表
    if (!unscheduled.isEmpty()) {
        QFont font;
        font.setPointSize(8);
        auto* label = target->addText(
            QStringLiteral("未排期：") + unscheduled.join(QStringLiteral("、")), font);
        label->setDefaultTextColor(secondaryTextColor());
        label->setPos(4, kAxisHeight + rows * kRowHeight + 4);
    }

    // 日期宽度不是文字宽度：把年月和未排期列表纳入滚动范围，保留日期坐标与行高。
    QRectF visibleBounds(0, 0, sceneWidth, sceneHeight);
    for (QGraphicsItem *item : target->items())
    {
        if (item->type() == QGraphicsTextItem::Type ||
            item->type() == QGraphicsSimpleTextItem::Type)
            visibleBounds = visibleBounds.united(item->sceneBoundingRect());
    }
    target->setSceneRect(visibleBounds);
    drawImages();
}

void GanttView::setImages(const QVector<CanvasImage> &images)
{
    m_images = images;
    drawImages();
}
void GanttView::drawImages()
{
    QList<QGraphicsItem *> old;
    for (auto *item : scene()->items())
        if (!item->parentItem() && item->data(0x21C6).isValid())
            old.append(item);
    qDeleteAll(old);
    auto bounds = scene()->sceneRect();
    for (const auto &image : m_images)
    {
        auto *item = new CanvasImageItem(image);
        scene()->addItem(item);
        bounds = bounds.united(item->sceneBoundingRect().adjusted(-20, -20, 20, 20));
    }
    scene()->setSceneRect(bounds);
}

void GanttView::mousePressEvent(QMouseEvent* event) {
    if (isDateAxisAt(event->pos())) {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || !m_rangeStart.isValid()) {
        QGraphicsView::mousePressEvent(event);
        return;
    }
    // 命中点最上层可能是进度填充或文字，向上回溯到带任务ID的任务条本体
    QGraphicsItem* item = itemAt(event->pos());
    while (item != nullptr && !item->data(kBarDataRole).isValid()) {
        item = item->parentItem();
    }
    if (item == nullptr) {
        QGraphicsView::mousePressEvent(event);
        return;
    }
    const ID taskId = item->data(kBarDataRole).toString();
    const Task* task = nullptr;
    for (const Task& candidate : m_tasks) {
        if (candidate.id == taskId) {
            task = &candidate;
            break;
        }
    }
    if (task == nullptr || !task->startDate.has_value() || !task->endDate.has_value()) {
        QGraphicsView::mousePressEvent(event);
        return;
    }

    m_dragTaskId = taskId;
    m_dragItem = item;
    m_dragOriginalStart = *task->startDate;
    m_dragOriginalEnd = *task->endDate;
    m_dragPressScenePos = mapToScene(event->pos());

    // 条两端 8px 内拖动改端，其余整体平移；里程碑只能整体移动
    const GanttLayout layout(m_pixelsPerDay);
    const int startX = layout.xForDate(m_dragOriginalStart, m_rangeStart);
    const int endX = layout.xForDate(m_dragOriginalEnd, m_rangeStart) + m_pixelsPerDay;
    const qreal x = m_dragPressScenePos.x();
    if (task->milestone) {
        m_dragMode = DragMode::Move;
    } else if (qAbs(x - startX) <= 8.0) {
        m_dragMode = DragMode::ResizeStart;
    } else if (qAbs(x - endX) <= 8.0) {
        m_dragMode = DragMode::ResizeEnd;
    } else {
        m_dragMode = DragMode::Move;
    }
    event->accept();
}

void GanttView::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragMode == DragMode::None) {
        QGraphicsView::mouseMoveEvent(event);
        return;
    }
    const GanttLayout layout(m_pixelsPerDay);
    const QDate pressDate = layout.dateForX(qRound(m_dragPressScenePos.x()), m_rangeStart);
    const QDate currentDate = layout.dateForX(qRound(mapToScene(event->pos()).x()), m_rangeStart);
    const int deltaDays = pressDate.daysTo(currentDate);

    // 整体平移保留原位移预览；改端画只读虚线范围，松开后才请求命令提交。
    if (m_dragItem != nullptr) {
        if (m_dragMode == DragMode::Move)
        {
            m_dragItem->setPos(deltaDays * m_pixelsPerDay, 0.0);
        }
        else
        {
            const auto dates =
                shiftTaskDates(m_dragOriginalStart, m_dragOriginalEnd, deltaDays,
                               m_dragMode == DragMode::ResizeStart ? GanttDragMode::ResizeStart
                                                                   : GanttDragMode::ResizeEnd);
            if (!m_dragPreview)
            {
                m_dragPreview = scene()->addRect(QRectF(), QPen(primaryColor(), 1.5, Qt::DashLine),
                                                 QBrush(mintAccent()));
                m_dragPreview->setOpacity(0.9);
                m_dragPreview->setZValue(10);
                m_dragPreview->setData(kPreviewDataRole, true);
                m_dragPreview->setAcceptedMouseButtons(Qt::NoButton);
                auto *label = new QGraphicsSimpleTextItem(m_dragPreview);
                label->setBrush(primaryColor());
                label->setData(kPreviewDataRole, true);
                label->setAcceptedMouseButtons(Qt::NoButton);
            }
            const qreal x = layout.xForDate(dates.start, m_rangeStart);
            const qreal width = (dates.start.daysTo(dates.end) + 1) * m_pixelsPerDay;
            const QRectF rect(x, rowTop(rowForTask(m_dragTaskId)), width,
                              kRowHeight - 2 * kBarMargin);
            m_dragPreview->setRect(rect);
            auto *label =
                static_cast<QGraphicsSimpleTextItem *>(m_dragPreview->childItems().first());
            label->setText(dates.start.toString("yyyy-MM-dd") + QStringLiteral(" → ") +
                           dates.end.toString("yyyy-MM-dd"));
            label->setPos(rect.right() + 8, rect.top());
        }
    }
    event->accept();
}

void GanttView::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragMode == DragMode::None) {
        QGraphicsView::mouseReleaseEvent(event);
        return;
    }
    const GanttLayout layout(m_pixelsPerDay);
    const QDate pressDate = layout.dateForX(qRound(m_dragPressScenePos.x()), m_rangeStart);
    const QDate currentDate = layout.dateForX(qRound(mapToScene(event->pos()).x()), m_rangeStart);
    const int deltaDays = pressDate.daysTo(currentDate);

    GanttDragMode dragMode = GanttDragMode::Move;
    if (m_dragMode == DragMode::ResizeStart) {
        dragMode = GanttDragMode::ResizeStart;
    } else if (m_dragMode == DragMode::ResizeEnd) {
        dragMode = GanttDragMode::ResizeEnd;
    }
    const GanttDateRange shifted =
        shiftTaskDates(m_dragOriginalStart, m_dragOriginalEnd, deltaDays, dragMode);

    if (m_dragItem != nullptr) {
        m_dragItem->setPos(0.0, 0.0);
    }
    const ID taskId = m_dragTaskId;
    const bool changed =
        shifted.start != m_dragOriginalStart || shifted.end != m_dragOriginalEnd;

    m_dragMode = DragMode::None;
    m_dragItem = nullptr;
    m_dragTaskId.clear();

    rebuild();   // 先回到模型状态；调用方提交后由 setTasks 再刷新
    if (changed) {
        emit taskDatesEdited(taskId, shifted.start, shifted.end);
    }
    event->accept();
}

}  // namespace lingya
