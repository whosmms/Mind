#pragma once
#include <QEvent>
#include <QLabel>
#include <QTimer>

namespace lingya
{
class CanvasNotice final : public QLabel
{
  public:
    static void showOn(QWidget *surface, const QString &message)
    {
        for (auto *child :
             surface->findChildren<QLabel *>("canvasNotice", Qt::FindDirectChildrenOnly))
            if (auto *notice = dynamic_cast<CanvasNotice *>(child))
            {
                notice->display(message);
                return;
            }
        (new CanvasNotice(surface))->display(message);
    }

  private:
    explicit CanvasNotice(QWidget *surface) : QLabel(surface)
    {
        setObjectName("canvasNotice");
        setAccessibleName(QStringLiteral("操作提示"));
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        setMargin(10);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAutoFillBackground(true);
        parentWidget()->installEventFilter(this);
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, this, &QWidget::hide);
    }
    void position()
    {
        setFixedWidth(qMin(420, qMax(100, parentWidget()->width() - 32)));
        adjustSize();
        move(qMax(4, parentWidget()->width() - width() - 16),
             qMax(4, parentWidget()->height() - height() - 54));
    }
    bool eventFilter(QObject *obj, QEvent *e) override
    {
        if (obj == parentWidget() && e->type() == QEvent::Resize && isVisible())
            position();
        return QLabel::eventFilter(obj, e);
    }
    void display(const QString &message)
    {
        setText(message);
        position();
        show();
        raise();
        timeout.start(10000);
    }
    QTimer timeout;
};
} // namespace lingya
