#pragma once
#include "domain/Domain.h"
#include <QFont>
#include <QGraphicsItem>
#include <QIcon>
#include <QImage>
#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <QTextLayout>

namespace lingya {

// 通用节点图元：完整标题换行和尺寸测量；测量结果可供乙的布局使用。
class NodeItem : public QGraphicsItem {
public:
  NodeItem(const QString &title, const QFont &font, QGraphicsItem *parent = nullptr,
           const QString &iconId = QString(), const NodeStyle &style = NodeStyle{},
           const QString &imagePng = QString());

  // 渲染副本中合并默认值与局部覆盖，不回写领域数据。
  static NodeStyle resolvedStyle(const NodeStyle &defaults, const NodeStyleOverride &override);
  static QFont styledFont(const QFont &fallback, const NodeStyle &style);
  static QString displayTitle(const BaseNode &node);

  // 仅识别内置ID，未知值不作为文件/网络路径读取。
  static QIcon iconForId(const QString &id);

  QRectF boundingRect() const override;
  QPainterPath shape() const override;
  QPointF horizontalAnchor(bool right) const;
  QRectF textRect() const;
  NodeStyle nodeStyle() const;
  void setCutPending(bool pending);
  // 稳定ID用于画布事件定位；可见边框用于连线端点，均不持有领域对象指针。
  void setNodeId(const QString &id);
  QString nodeId() const;
  void enableAddHandle();
  static constexpr int kFoldRole = 0x21CD;
  void setFoldHandle(int children, bool collapsed);
  bool matches(const BaseNode &node, const QFont &font, const NodeStyle &style) const;
  void setEditing(bool editing)
  {
      m_editing = editing;
      if (m_addHandle)
          m_addHandle->setVisible(m_editing || isSelected() || m_hovered);
      update();
  }
  QFont titleFont() const
  {
      return m_font;
  }

protected:
  QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;
  void hoverEnterEvent(QGraphicsSceneHoverEvent *) override;
  void hoverLeaveEvent(QGraphicsSceneHoverEvent *) override;

public:
  QRectF nodeRect() const;
  void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
  // 与画布同一绘制函数，但不带选择/剪切标记，供只读导出使用。
  void paintSnapshot(QPainter *painter) const;

private:
    void paintContent(QPainter *painter, bool selected, bool cutPending) const;
    QTextLayout m_textLayout;
    QString m_title;
    QString m_nodeId;
    QString m_sourceIcon, m_imageData;
    bool m_editing = false;
    QFont m_font;
    QRectF m_rect;
    QRectF m_textRect;
    QIcon m_icon;
    QImage m_image;
    QRectF m_imageRect;
    QGraphicsItem *m_foldHandle = nullptr;
    int m_foldCount = -1;
    bool m_folded = false;
    QGraphicsItem *m_addHandle = nullptr;
    bool m_hovered = false;
    NodeStyle m_style;
    bool m_cutPending = false;
    QPainterPath m_shape;
    QRectF m_iconRect;
};

}  // namespace lingya
