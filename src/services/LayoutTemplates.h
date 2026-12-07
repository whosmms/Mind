#pragma once
#include "services/TemplateLibrary.h"

namespace lingya::TemplateLibrary::layouts
{
// 根占序号 0，后续主题的父序号指向前面已经建立的主题。无固定坐标时使用原生布局。
struct Topic
{
    int parent;
    QString title;
    std::optional<QPointF> position{};
};
struct Tree
{
    Entry entry;
    QString root;
    QVector<Topic> topics;
};
const QVector<Tree> trees{
    {{"layout-map-radial", "放射星图", "mindmap", "一个中心向八个方向发散，铺开问题的不同视角"},
     "观察一个问题",
     {{0, "现象", QPointF(0, -220)},
      {0, "对象", QPointF(215, -155)},
      {0, "环境", QPointF(340, 0)},
      {0, "限制", QPointF(215, 155)},
      {0, "机会", QPointF(0, 220)},
      {0, "资源", QPointF(-215, 155)},
      {0, "证据", QPointF(-340, 0)},
      {0, "疑问", QPointF(-215, -155)}}},
    {{"layout-map-matrix", "四象限", "mindmap", "中心连到四个象限，按重要性和紧急程度分组"},
     "优先级",
     {{0, "重要且紧急", QPointF(-220, -110)},
      {0, "重要不紧急", QPointF(220, -110)},
      {0, "紧急不重要", QPointF(-220, 110)},
      {0, "暂缓处理", QPointF(220, 110)}}},
    {{"layout-map-steps", "阶梯推演", "mindmap", "沿右下方逐级深入，从现象推演到验证"},
     "观察现象",
     {{0, "提出问题", QPointF(200, 85)},
      {1, "建立假设", QPointF(400, 170)},
      {2, "推导预期", QPointF(600, 255)},
      {3, "验证结论", QPointF(800, 340)}}},
    {{"layout-fish-chain", "单骨深挖", "fishbone", "沿一根主骨连续追问，追到可验证的根因"},
     "交付延误",
     {{0, "验收推迟"}, {1, "返工增多"}, {2, "标准不清"}, {3, "缺少验收样例"}}},
    {{"layout-fish-pair", "双骨对照", "fishbone", "上下两根主骨，对照内部与外部原因"},
     "差异来自哪里",
     {{0, "内部因素"},
      {0, "外部因素"},
      {1, "流程"},
      {1, "工具"},
      {1, "能力"},
      {2, "供应"},
      {2, "环境"},
      {2, "需求"}}},
    {{"layout-fish-eight", "八骨速查", "fishbone", "八根短骨沿主轴交错，快速检查八类影响因素"},
     "逐项排查",
     {{0, "人员"},
      {0, "设备"},
      {0, "材料"},
      {0, "方法"},
      {0, "测量"},
      {0, "环境"},
      {0, "信息"},
      {0, "时间"}}}};
} // namespace lingya::TemplateLibrary::layouts
