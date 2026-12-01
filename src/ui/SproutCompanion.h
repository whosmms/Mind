#pragma once

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QTimer>

namespace lingya
{
// 编辑区的浮动入口。位置相对于工作区，与工程坐标和缩放互相独立。
class SproutCompanion final : public QAbstractButton
{
    Q_OBJECT
  public:
    explicit SproutCompanion(QWidget *parent);

  protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

  private:
    QRect travelBounds() const;
    void placeInWorkspace();
    void trackPointer(const QPoint &globalPosition);
    void endGesture();

    QTimer m_animation;
    QElapsedTimer m_clock;
    QPointF m_relativePosition{1.0, 1.0};
    QPoint m_grabOffset;
    QPoint m_pressGlobal;
    bool m_hovered = false;
    bool m_tracking = false;
    bool m_dragging = false;
};
} // namespace lingya
