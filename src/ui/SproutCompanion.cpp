#include "ui/SproutCompanion.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QEnterEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <cmath>

namespace lingya
{
namespace
{
constexpr int kWidth = 76;
constexpr int kHeight = 80;
constexpr int kMinHeight = 48;
constexpr int kMaxHeight = 160;
constexpr auto kPositionKey = "appearance/sproutPosition";
constexpr auto kHeightKey = "appearance/sproutHeight";
const QColor kInk("#205746");

bool isLeft(Qt::Corner corner)
{
    return corner == Qt::TopLeftCorner || corner == Qt::BottomLeftCorner;
}

bool isTop(Qt::Corner corner)
{
    return corner == Qt::TopLeftCorner || corner == Qt::TopRightCorner;
}

QPen outline(const QColor &color, qreal width)
{
    return QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
}

void drawCrown(QPainter &p, qreal sway)
{
    p.save();
    p.translate(40, 35);
    p.rotate(sway);
    p.setPen(outline(kInk, 1.9));
    QPainterPath left;
    left.moveTo(-0.5, -5);
    left.cubicTo(-12, -4, -21, -12, -21, -22);
    left.cubicTo(-10, -23, -1, -18, -0.5, -5);
    left.closeSubpath();
    p.setBrush(QColor("#8ED8A1"));
    p.drawPath(left);
    QPainterPath right;
    right.moveTo(0, -8);
    right.cubicTo(-1, -19, 9, -28, 23, -29);
    right.cubicTo(23, -17, 14, -7, 0, -8);
    right.closeSubpath();
    p.setBrush(QColor("#4BB88C"));
    p.drawPath(right);
    QPainterPath sprig;
    sprig.moveTo(-14, -17);
    sprig.quadTo(-4, -14, 0, -5);
    sprig.moveTo(0, 1);
    sprig.cubicTo(-1, -11, 6, -17, 15, -22);
    p.setPen(outline(QColor("#277954"), 1.45));
    p.setBrush(Qt::NoBrush);
    p.drawPath(sprig);
    p.restore();
}

void drawSprout(QPainter &p, qreal wave, bool curious, bool carried, bool blink)
{
    p.setPen(Qt::NoPen);
    QRadialGradient shadow(40, 72, 26);
    shadow.setColorAt(0.0, QColor(29, 80, 57, 48));
    shadow.setColorAt(1.0, QColor(29, 80, 57, 0));
    p.save();
    p.translate(0, 72);
    p.scale(1, 0.19);
    p.translate(0, -72);
    p.setBrush(shadow);
    p.drawEllipse(QPointF(40, 72), 26, 26);
    p.restore();

    p.translate(0, carried ? -2.0 : wave * 0.8);
    p.translate(40, 53);
    p.rotate(carried ? -6.5 : curious ? -2.5 : wave * 1.4);
    p.translate(-40, -53);
    drawCrown(p, wave * 4.5 + (curious ? 4.0 : 0.0));

    // 两只根须脚收在果实下面，提起来时微微垂下。
    p.setPen(outline(kInk, 1.7));
    p.setBrush(QColor("#80BA85"));
    p.drawEllipse(QRectF(24, 64, 10, carried ? 9 : 7));
    p.drawEllipse(QRectF(45, 64, 11, carried ? 10 : 7));

    QLinearGradient seed(28, 34, 49, 69);
    seed.setColorAt(0.0, QColor("#FFFFED"));
    seed.setColorAt(0.62, QColor("#F7F4CD"));
    seed.setColorAt(1.0, QColor("#CFE4AB"));
    QPainterPath body;
    body.moveTo(39.5, 31.5);
    body.cubicTo(50, 31, 60, 38, 62.5, 51);
    body.cubicTo(65.5, 63, 55, 69.5, 40, 69.5);
    body.cubicTo(24, 70, 14.5, 64, 16.5, 52);
    body.cubicTo(18, 41, 27.5, 33, 39.5, 31.5);
    body.closeSubpath();
    p.setPen(outline(kInk, 2.0));
    p.setBrush(seed);
    p.drawPath(body);

    p.setBrush(Qt::NoBrush);
    p.setPen(outline(QColor(255, 255, 255, 205), 2.3));
    p.drawArc(QRectF(21, 36, 36, 32), 100 * 16, 42 * 16);

    // 叶形小手的姿势随问候和拖动变化。
    QPainterPath arms;
    arms.moveTo(20, 55);
    arms.quadTo(carried ? 8 : 14, carried ? 45 : 51, carried ? 11 : 14, carried ? 52 : 58);
    arms.quadTo(15, 63, 21, 60);
    arms.moveTo(59, 55);
    if (curious && !carried)
    {
        const qreal tip = 68 + 2 * wave;
        arms.cubicTo(63, 52, tip - 3, 43, tip, 44);
        arms.quadTo(tip + 3, 48, 65, 56);
    }
    else
        arms.quadTo(carried ? 68 : 64, carried ? 44 : 51, carried ? 68 : 66, carried ? 50 : 58);
    arms.quadTo(65, 62, 59, 60);
    p.setPen(outline(kInk, 1.55));
    p.setBrush(QColor("#D9EDB3"));
    p.drawPath(arms);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#F2B79A"));
    p.drawEllipse(QRectF(22.5, 54, 6, 3));
    p.drawEllipse(QRectF(50, 53.8, 6, 3));
    p.setPen(outline(kInk, 2.1));
    p.setBrush(kInk);
    for (const qreal x : {30.5, 47.5})
    {
        if (blink || (curious && !carried))
        {
            QPainterPath eye;
            eye.moveTo(x - 2.1, 51);
            eye.quadTo(x, blink ? 52.1 : 46.4, x + 2.1, 51);
            p.setBrush(Qt::NoBrush);
            p.drawPath(eye);
        }
        else
        {
            p.setPen(Qt::NoPen);
            p.setBrush(kInk);
            p.drawEllipse(QPointF(x, 50), carried ? 2.5 : 2.2, carried ? 3.2 : 2.7);
            p.setBrush(QColor("#FFFEE9"));
            p.drawEllipse(QPointF(x - 0.55, 49.1), 0.65, 0.65);
        }
    }
    p.setPen(outline(kInk, 1.65));
    if (carried)
    {
        p.setBrush(QColor("#A66453"));
        p.drawEllipse(QPointF(39.7, 56.3), 2.0, 2.45);
    }
    else
    {
        QPainterPath smile;
        smile.moveTo(36.7, 54.3);
        smile.quadTo(39.7, curious ? 60.2 : 57.7, 42.7, 54.2);
        p.setBrush(Qt::NoBrush);
        p.drawPath(smile);
    }
}
} // namespace

SproutCompanion::SproutCompanion(QWidget *parent) : QAbstractButton(parent), m_menu(new QMenu(this))
{
    setObjectName(QStringLiteral("sproutCompanion"));
    setAccessibleName(QStringLiteral("小灵芽，打开 AI 创作"));
    setAccessibleDescription(QStringLiteral(
        "单击或按回车、空格打开 AI 创作。拖动身体移动，拖动角标调整大小，右键可关闭。"));
    setToolTip(QStringLiteral("单击打开 AI 创作 · 拖动身体移动 · 拖动角标缩放 · 右键关闭"));
    setFocusPolicy(Qt::TabFocus);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    m_menu->setObjectName(QStringLiteral("sproutContextMenu"));
    auto *close = m_menu->addAction(QStringLiteral("关闭小灵芽"), this,
                                    [this]
                                    {
                                        m_menu->close();
                                        emit closeRequested();
                                    });
    close->setObjectName(QStringLiteral("closeSprout"));
    QSettings settings;
    const int savedHeight = settings.value(kHeightKey, kHeight).toInt();
    if (savedHeight >= kMinHeight && savedHeight <= kMaxHeight)
        m_preferredHeight = savedHeight;
    const auto saved = settings.value(kPositionKey);
    if (saved.canConvert<QPointF>())
    {
        const QPointF position = saved.toPointF();
        if (std::isfinite(position.x()) && std::isfinite(position.y()) && position.x() >= 0.0 &&
            position.x() <= 1.0 && position.y() >= 0.0 && position.y() <= 1.0)
            m_relativePosition = position;
    }
    m_animation.setInterval(80);
    connect(&m_animation, &QTimer::timeout, this, qOverload<>(&SproutCompanion::update));
    parent->installEventFilter(this);
    placeInWindow();
}

QRect SproutCompanion::handleRect(Qt::Corner corner) const
{
    const int extent = qMin(16, qMin(width(), height()) / 2);
    return QRect(isLeft(corner) ? 0 : width() - extent, isTop(corner) ? 0 : height() - extent,
                 extent, extent);
}

Qt::Corner SproutCompanion::inwardCorner() const
{
    const int right = parentWidget()->width() - x() - width();
    const int bottom = parentWidget()->height() - y() - height();
    const bool inwardX =
        right < qRound(kMaxHeight * qreal(kWidth) / kHeight) - width() && x() > right;
    const bool inwardY = bottom < kMaxHeight - height() && y() > bottom;
    if (inwardX)
        return inwardY ? Qt::TopLeftCorner : Qt::BottomLeftCorner;
    return inwardY ? Qt::TopRightCorner : Qt::BottomRightCorner;
}

std::optional<Qt::Corner> SproutCompanion::handleAt(const QPoint &point) const
{
    for (const auto corner : {Qt::BottomRightCorner, inwardCorner()})
        if (handleRect(corner).contains(point))
            return corner;
    return {};
}

void SproutCompanion::updatePointerCursor(const QPoint &point)
{
    const auto handle = handleAt(point);
    if (handle)
        setCursor(isLeft(*handle) == isTop(*handle) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
    else
        setCursor(Qt::PointingHandCursor);
}

QSize SproutCompanion::fittedSize(int preferredHeight) const
{
    const QSize available = parentWidget()->size();
    const int h =
        qMin(preferredHeight, qMin(available.height(), available.width() * kHeight / kWidth));
    return QSize(qRound(h * qreal(kWidth) / kHeight), h);
}

void SproutCompanion::placeInWindow()
{
    setFixedSize(fittedSize(m_preferredHeight));
    const auto room = parentWidget()->size() - size();
    move(qRound(m_relativePosition.x() * room.width()),
         qRound(m_relativePosition.y() * room.height()));
}

void SproutCompanion::moveInsideWindow(const QPoint &position)
{
    const auto room = parentWidget()->size() - size();
    move(qBound(0, position.x(), room.width()), qBound(0, position.y(), room.height()));
    if (room.width() > 0)
        m_relativePosition.setX(qreal(x()) / room.width());
    if (room.height() > 0)
        m_relativePosition.setY(qreal(y()) / room.height());
}

bool SproutCompanion::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget())
    {
        if (event->type() == QEvent::Resize)
            placeInWindow();
        if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show ||
            event->type() == QEvent::ChildAdded)
            QTimer::singleShot(0, this,
                               [this]
                               {
                                   if (isVisible())
                                       raise();
                               });
    }
    return QAbstractButton::eventFilter(watched, event);
}

bool SproutCompanion::event(QEvent *event)
{
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
    {
        m_hovered = event->type() == QEvent::Enter;
        if (m_hovered && m_gesture == Gesture::None)
            updatePointerCursor(static_cast<QEnterEvent *>(event)->position().toPoint());
        update();
    }
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate)
        endGesture();
    return QAbstractButton::event(event);
}

void SproutCompanion::showEvent(QShowEvent *event)
{
    QAbstractButton::showEvent(event);
    placeInWindow();
    raise();
    m_clock.start();
    m_animation.start();
}

void SproutCompanion::hideEvent(QHideEvent *event)
{
    m_animation.stop();
    m_hovered = false;
    endGesture();
    QAbstractButton::hideEvent(event);
}

void SproutCompanion::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.save();
    const qreal scale = qMin(width() / 80.0, height() / 80.0);
    p.translate((width() - 80 * scale) / 2, (height() - 80 * scale) / 2);
    p.scale(scale, scale);
    if (hasFocus())
    {
        QPen focus = outline(palette().color(QPalette::Highlight), 1.8);
        focus.setStyle(Qt::DashLine);
        p.setPen(focus);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(2, 2, 76, 76), 15, 15);
    }
    const auto elapsed = m_clock.isValid() ? m_clock.elapsed() : 0;
    const bool blink = elapsed % 4100 >= 3900;
    drawSprout(p, std::sin(elapsed / 650.0), m_hovered, m_gesture == Gesture::Moving, blink);
    p.restore();
    if (m_hovered || hasFocus() || m_gesture == Gesture::Resizing)
    {
        const auto extra = m_gesture == Gesture::Resizing ? m_gripCorner : inwardCorner();
        auto paintGrip = [&](Qt::Corner corner)
        {
            p.save();
            p.translate(handleRect(corner).center());
            p.scale(isLeft(corner) ? -1 : 1, isTop(corner) ? -1 : 1);
            p.setPen(outline(kInk, 1.2));
            p.setBrush(QColor("#EDF7E9"));
            p.drawRoundedRect(QRectF(-6, -6, 13, 13), 4, 4);
            p.drawLine(QPointF(-2.8, 2.3), QPointF(2.3, -2.8));
            p.drawLine(QPointF(0.5, 3.3), QPointF(3.3, 0.5));
            p.restore();
        };
        paintGrip(Qt::BottomRightCorner);
        if (extra != Qt::BottomRightCorner)
            paintGrip(extra);
    }
}

void SproutCompanion::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton)
    {
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton)
    {
        QAbstractButton::mousePressEvent(event);
        return;
    }
    m_pressGlobal = event->globalPosition().toPoint();
    m_grabOffset = event->position().toPoint();
    m_pressRect = geometry();
    const auto handle = handleAt(m_grabOffset);
    m_gesture = handle ? Gesture::HandlePressed : Gesture::BodyPressed;
    if (handle)
        m_gripCorner = *handle;
    event->accept();
}

void SproutCompanion::trackPointer(const QPoint &globalPosition)
{
    const QPoint delta = globalPosition - m_pressGlobal;
    if (m_gesture == Gesture::HandlePressed || m_gesture == Gesture::BodyPressed)
    {
        if (delta.manhattanLength() < QApplication::startDragDistance())
            return;
        m_gesture = m_gesture == Gesture::HandlePressed ? Gesture::Resizing : Gesture::Moving;
    }
    if (m_gesture == Gesture::Moving)
    {
        setCursor(Qt::ClosedHandCursor);
        moveInsideWindow(parentWidget()->mapFromGlobal(globalPosition) - m_grabOffset);
    }
    else if (m_gesture == Gesture::Resizing)
    {
        const bool left = isLeft(m_gripCorner);
        const bool top = isTop(m_gripCorner);
        const qreal ratio = qreal(kWidth) / kHeight;
        // 将指针位移投影到手柄对角线；用按下时的对角作锚点，避免夹紧后往返漂移。
        const qreal dh =
            ((left ? -delta.x() : delta.x()) * ratio + (top ? -delta.y() : delta.y())) /
            (1.0 + ratio * ratio);
        m_preferredHeight = qBound(kMinHeight, m_pressRect.height() + qRound(dh), kMaxHeight);
        setFixedSize(fittedSize(m_preferredHeight));
        const QPoint anchored(left ? m_pressRect.right() + 1 - width() : m_pressRect.x(),
                              top ? m_pressRect.bottom() + 1 - height() : m_pressRect.y());
        moveInsideWindow(anchored);
    }
    update();
}

void SproutCompanion::mouseMoveEvent(QMouseEvent *event)
{
    if (m_gesture == Gesture::None || !event->buttons().testFlag(Qt::LeftButton))
    {
        updatePointerCursor(event->position().toPoint());
        QAbstractButton::mouseMoveEvent(event);
        return;
    }
    trackPointer(event->globalPosition().toPoint());
    event->accept();
}

void SproutCompanion::endGesture()
{
    if (m_gesture == Gesture::None)
        return;
    m_gesture = Gesture::None;
    updatePointerCursor(mapFromGlobal(QCursor::pos()));
    update();
}

void SproutCompanion::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton)
    {
        event->accept();
        openMenu(event->globalPosition().toPoint());
        return;
    }
    if (m_gesture == Gesture::None || event->button() != Qt::LeftButton)
    {
        QAbstractButton::mouseReleaseEvent(event);
        return;
    }
    trackPointer(event->globalPosition().toPoint());
    const bool activate =
        m_gesture == Gesture::BodyPressed && rect().contains(event->position().toPoint());
    if (m_gesture == Gesture::Moving || m_gesture == Gesture::Resizing)
    {
        QSettings settings;
        settings.setValue(kPositionKey, m_relativePosition);
        if (m_gesture == Gesture::Resizing)
            settings.setValue(kHeightKey, m_preferredHeight);
    }
    endGesture();
    event->accept();
    if (activate)
        click();
}

void SproutCompanion::openMenu(const QPoint &globalPosition)
{
    endGesture();
    if (!m_menu->isVisible())
        m_menu->popup(globalPosition);
}

void SproutCompanion::contextMenuEvent(QContextMenuEvent *event)
{
    event->accept();
    openMenu(event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(rect().center())
                                                            : event->globalPos());
}

void SproutCompanion::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Menu ||
        (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier))
    {
        event->accept();
        if (!event->isAutoRepeat())
            openMenu(mapToGlobal(rect().center()));
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::KeypadModifier))
    {
        event->accept();
        if (!event->isAutoRepeat())
            click();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}
} // namespace lingya
