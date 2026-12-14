#pragma once

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QTimer>
#include <optional>

class QMenu;

namespace lingya
{
// 主窗口的浮动入口。位置和大小属于本机外观偏好。
class SproutCompanion final : public QAbstractButton
{
    Q_OBJECT
  public:
    explicit SproutCompanion(QWidget *parent);

  signals:
    void closeRequested();

  protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

  private:
    enum class Gesture
    {
        None,
        BodyPressed,
        Moving,
        HandlePressed,
        Resizing
    };
    QRect handleRect(Qt::Corner corner) const;
    Qt::Corner inwardCorner() const;
    Qt::Corner extraGrip() const;
    std::optional<Qt::Corner> handleAt(const QPoint &point) const;
    void updatePointerCursor(const QPoint &point);
    void updateHitRegion();
    QSize fittedSize(int height) const;
    void placeInWindow();
    void moveInsideWindow(const QPoint &position);
    void trackPointer(const QPoint &globalPosition);
    void endGesture();
    void populateMenu();
    void updateAnimation();
    void openMenu(const QPoint &globalPosition);

    QTimer m_animation;
    QElapsedTimer m_clock;
    QPointF m_relativePosition{0.97, 0.91};
    bool m_customPosition = false;
    QPoint m_grabOffset;
    QPoint m_pressGlobal;
    QRect m_pressRect;
    QSize m_maskSize;
    Qt::Corner m_maskCorner = Qt::BottomRightCorner;
    int m_preferredHeight = 80;
    Qt::Corner m_gripCorner = Qt::BottomRightCorner;
    Gesture m_gesture = Gesture::None;
    QMenu *m_menu;
    bool m_hovered = false;
    bool m_motionPaused = false;
};
} // namespace lingya
