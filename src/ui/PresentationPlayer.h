#pragma once
#include <QApplication>
#include <QDialog>
#include <QGraphicsView>
#include <QKeyEvent>
#include <QPointer>
#include <QVariantAnimation>
#include <functional>

namespace lingya
{
class PresentationPlayer : public QDialog
{
  public:
    explicit PresentationPlayer(QWidget *parent) : QDialog(parent)
    {
        m_camera.setDuration(300);
        m_camera.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&m_camera, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) { setFrame(value.toRectF()); });
    }
    void moveCamera(QGraphicsView *presenter, QGraphicsView *audience, const QRectF &target)
    {
        m_presenter = presenter;
        m_audience = audience;
        m_camera.stop();
        if (m_started && isVisible())
        {
            const auto current =
                presenter->mapToScene(presenter->viewport()->rect()).boundingRect();
            m_camera.setStartValue(current);
            m_camera.setEndValue(target);
            m_camera.start();
        }
        else
            setFrame(target);
        m_started = true;
    }
    std::function<void(int)> keyAction;

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (!QApplication::activePopupWidget() &&
            (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress))
        {
            auto *key = static_cast<QKeyEvent *>(event);
            const bool plain =
                key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier;
            if (plain && (key->key() == Qt::Key_Right || key->key() == Qt::Key_Left ||
                          key->key() == Qt::Key_Space || key->key() == Qt::Key_Escape ||
                          key->key() == Qt::Key_Home || key->key() == Qt::Key_End))
            {
                key->accept();
                if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && keyAction)
                    keyAction(key->key());
                return true;
            }
        }
        return QDialog::eventFilter(watched, event);
    }

  private:
    void setFrame(const QRectF &rect)
    {
        if (m_presenter)
            m_presenter->fitInView(rect, Qt::KeepAspectRatio);
        if (m_audience)
            m_audience->fitInView(rect, Qt::KeepAspectRatio);
    }
    QVariantAnimation m_camera;
    QPointer<QGraphicsView> m_presenter, m_audience;
    bool m_started = false;
};
} // namespace lingya
