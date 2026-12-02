#pragma once
#include <QGraphicsItem>
#include <QMap>
#include <QVariantAnimation>
#include <functional>

namespace lingya
{
// 布局把最终位置立即交给命中、存盘与撤销。短时偏移只属于屏幕绘制。
class CanvasMotion final : public QVariantAnimation
{
  public:
    explicit CanvasMotion(QObject *parent) : QVariantAnimation(parent)
    {
        setDuration(175);
        setEasingCurve(QEasingCurve::OutCubic);
        setStartValue(0.0);
        setEndValue(1.0);
        connect(this, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value)
                {
                    const auto t = value.toReal();
                    for (auto it = offsets.cbegin(); it != offsets.cend(); ++it)
                    {
                        const auto move = it.value() * (1 - t);
                        it.key()->setTransform(QTransform::fromTranslate(move.x(), move.y()));
                    }
                    if (redraw)
                        redraw();
                });
        connect(this, &QVariantAnimation::finished, this,
                [this]
                {
                    offsets.clear();
                    redraw = {};
                });
    }
    void settle(bool refresh = true)
    {
        stop();
        for (auto *item : offsets.keys())
            item->setTransform(QTransform{});
        offsets.clear();
        auto draw = std::move(redraw);
        redraw = {};
        if (refresh && draw)
            draw();
    }
    void moveNodes(QMap<QGraphicsItem *, QPointF> moves, std::function<void()> draw)
    {
        if (moves.isEmpty())
            return;
        offsets = std::move(moves);
        redraw = std::move(draw);
        start();
    }

  private:
    QMap<QGraphicsItem *, QPointF> offsets;
    std::function<void()> redraw;
};
} // namespace lingya
