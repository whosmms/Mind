#include "ui/TemplateGallery.h"
#include "layout/FishboneLayout.h"
#include "layout/TreeLayout.h"
#include "services/TemplateLibrary.h"
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
namespace lingya
{
QIcon TemplateGallery::preview(const QString &id)
{
    const auto result = TemplateLibrary::create(id);
    return std::holds_alternative<Project>(result) ? preview(std::get<Project>(result)) : QIcon{};
}

QIcon TemplateGallery::preview(const Project &p)
{
    QPixmap pixmap(240, 112);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (p.sheets.isEmpty())
        return QIcon{};
    QMap<ID, QPointF> points;
    QMap<ID, QString> titles;
    QVector<QPair<ID, ID>> edges;
    QVector<QLineF> schematic;
    ID root;
    if (const auto *tree = std::get_if<TreeSheet>(&p.sheets.first()))
    {
        root = tree->rootId;
        for (const auto &node : tree->nodes)
            titles.insert(node.id, node.title.simplified());
        if (tree->kind == "fishbone")
        {
            QVector<FishboneLayout::NodeSize> sizes;
            for (const auto &n : tree->nodes)
                sizes.append({n.id, 90, 34});
            const auto layout = FishboneLayout::layout(*tree, sizes);
            if (const auto *result = std::get_if<FishboneLayout::Result>(&layout))
                for (const auto &n : result->positions)
                    points[n.id] = {n.x, n.y};
        }
        else
        {
            QVector<TreeLayout::NodeSize> sizes;
            for (const auto &n : tree->nodes)
                sizes.append({n.id, 90, 34});
            const auto layout = TreeLayout::layout(*tree, sizes);
            if (const auto *positions = std::get_if<QVector<TreeLayout::NodePosition>>(&layout))
                for (const auto &n : *positions)
                    points[n.id] = {n.x, n.y};
        }
        if (tree->kind == "fishbone")
        {
            qreal tail = points[root].x() - 96;
            for (const auto &n : tree->nodes)
            {
                if (!n.parentId)
                    continue;
                const auto point = points[n.id];
                tail = qMin(tail, point.x() - 60);
                if (*n.parentId == root)
                {
                    const QPointF inner(point.x(), point.y() + (point.y() < 0 ? 17 : -17));
                    schematic.append(QLineF(
                        inner, QPointF(qMin(points[root].x() - 54, inner.x() + qAbs(inner.y())),
                                       points[root].y())));
                }
                else
                {
                    const auto parent = points[*n.parentId];
                    const QPointF elbow(parent.x() - 50, point.y());
                    schematic.append(
                        QLineF(parent - QPointF(40, 0), QPointF(elbow.x(), parent.y())));
                    schematic.append(QLineF(QPointF(elbow.x(), parent.y()), elbow));
                    schematic.append(QLineF(elbow, point + QPointF(40, 0)));
                }
            }
            schematic.append(QLineF(QPointF(tail, points[root].y()), points[root]));
        }
        else
            for (const auto &n : tree->nodes)
                if (n.parentId)
                    edges.append({*n.parentId, n.id});
    }
    else if (const auto *flow = std::get_if<FlowSheet>(&p.sheets.first()))
    {
        for (const auto &n : flow->nodes)
        {
            points[n.id] = n.position;
            titles.insert(n.id, n.title.simplified());
        }
        for (const auto &e : flow->edges)
            if (e.sourcePort == "right" && e.targetPort == "right")
            {
                const auto from = points[e.sourceId], to = points[e.targetId];
                const auto x = qMax(from.x(), to.x()) + 140;
                schematic.append(QLineF(from, QPointF(x, from.y())));
                schematic.append(QLineF(QPointF(x, from.y()), QPointF(x, to.y())));
                schematic.append(QLineF(QPointF(x, to.y()), to));
            }
            else
                edges.append({e.sourceId, e.targetId});
    }
    else
    {
        painter.setPen(QPen(QColor("#DDE6DF"), 1));
        for (int x = 20; x < 230; x += 35)
            painter.drawLine(x, 8, x, 102);
        for (qsizetype i = 0; i < qMin<qsizetype>(p.tasks.size(), 4); ++i)
        {
            painter.setBrush(QColor(i % 2 ? "#DDF2E7" : "#247A62"));
            painter.setPen(Qt::NoPen);
            const auto y = 12 + i * 22;
            painter.drawRoundedRect(QRectF(12 + i * 24, y, 60, 13), 3, 3);
            painter.setPen(QColor("#243A34"));
            painter.drawText(QRectF(78 + i * 24, y, 145 - i * 24, 14), Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(p.tasks.at(i).title, Qt::ElideRight,
                                                              145 - i * 24));
        }
        return QIcon(pixmap);
    }
    QRectF bounds;
    for (const auto &point : points)
        bounds = bounds.united(QRectF(point - QPointF(45, 17), QSizeF(90, 34)));
    for (const auto &line : schematic)
        bounds = bounds.united(QRectF(line.p1(), line.p2()).normalized());
    const auto scale = qMin(220.0 / qMax(1.0, bounds.width()), 92.0 / qMax(1.0, bounds.height()));
    painter.translate(120, 56);
    painter.scale(scale, scale);
    painter.translate(-bounds.center());
    painter.setPen(QPen(QColor("#91B7A8"), qMax(2.0, 1.0 / scale)));
    for (const auto &e : edges)
        painter.drawLine(points[e.first], points[e.second]);
    for (const auto &line : schematic)
        painter.drawLine(line);
    for (auto it = points.cbegin(); it != points.cend(); ++it)
    {
        painter.setBrush(QColor(it.key() == root ? "#247A62" : "#DDF2E7"));
        painter.setPen(QPen(QColor("#247A62"), 1.0 / scale));
        const QRectF card(it.value() - QPointF(40, 14), QSizeF(80, 28));
        painter.drawRoundedRect(card, 6, 6);
        if (scale >= 0.26)
        {
            QFont font = painter.font();
            font.setPixelSize(19);
            painter.setFont(font);
            painter.setPen(QColor(it.key() == root ? "#FFFFFF" : "#243A34"));
            painter.drawText(
                card, Qt::AlignCenter,
                painter.fontMetrics().elidedText(titles.value(it.key()), Qt::ElideRight, 72));
        }
    }
    return QIcon(pixmap);
}
TemplateGallery::TemplateGallery(bool allowStructure, QWidget *parent) : QDialog(parent)
{
    setObjectName("templateGallery");
    setWindowTitle(QStringLiteral("结构与模板"));
    resize(760, 650);
    auto *layout = new QVBoxLayout(this);
    if (allowStructure)
    {
        auto *title =
            new QLabel(QStringLiteral("当前导图结构：重新排布主题并清除手动位置，支持撤销"), this);
        title->setWordWrap(true);
        layout->addWidget(title);
        auto *row = new QHBoxLayout;
        const QStringList codes{"bilateral", "right", "left", "down", "up"},
            names{"双向", "向右", "向左", "向下", "向上"};
        for (int i = 0; i < codes.size(); ++i)
        {
            auto *button = new QPushButton(names[i], this);
            button->setAutoDefault(false);
            button->setObjectName("applyStructure_" + codes[i]);
            row->addWidget(button);
            connect(button, &QPushButton::clicked, this,
                    [this, code = codes[i]]
                    {
                        layoutCode = code;
                        accept();
                    });
        }
        layout->addLayout(row);
    }
    auto *caption =
        new QLabel(allowStructure ? QStringLiteral("或选择完整模板，插入新工作表，保留原有内容")
                                  : QStringLiteral("选择可编辑模板创建工程。所有模板均可使用"),
                   this);
    caption->setWordWrap(true);
    layout->addWidget(caption);
    auto *search = new QLineEdit(this);
    search->setObjectName("templateSearch");
    search->setAccessibleName(QStringLiteral("搜索全部模板"));
    search->setPlaceholderText(QStringLiteral("搜索模板名称、类型或用途"));
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto *tabs = new QTabWidget(this);
    tabs->setObjectName("templateKinds");
    layout->addWidget(tabs, 1);
    const QStringList kinds{"mindmap", "fishbone", "flowchart", "gantt"},
        names{"思维导图", "鱼骨图", "流程图", "甘特图"};
    auto *matches = new QListWidget(this);
    matches->setObjectName("templateMatches");
    matches->setAccessibleName(QStringLiteral("匹配的模板"));
    matches->setIconSize(QSize(96, 44));
    matches->setSelectionMode(QAbstractItemView::SingleSelection);
    matches->setUniformItemSizes(true);
    layout->addWidget(matches, 1);
    matches->hide();
    auto *empty = new QLabel(
        QStringLiteral("没有匹配的模板。可以换个关键词，或清空搜索查看全部模板。"), this);
    empty->setObjectName("templateSearchEmpty");
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    layout->addWidget(empty, 1);
    empty->hide();
    const auto entries = TemplateLibrary::entries();
    for (int type = 0; type < kinds.size(); ++type)
    {
        auto *scroll = new QScrollArea(tabs);
        scroll->setWidgetResizable(true);
        auto *page = new QWidget;
        auto *grid = new QGridLayout(page);
        grid->setAlignment(Qt::AlignTop);
        int at = 0;
        for (const auto &info : entries)
            if (info.kind == kinds[type])
            {
                auto *button = new QToolButton(page);
                button->setObjectName("template_" + info.id);
                button->setProperty("templateCard", true);
                button->setText(info.title);
                button->setToolTip(info.description);
                const auto icon = preview(info.id);
                button->setIcon(icon);
                auto *match = new QListWidgetItem(icon,
                                                  info.title + QStringLiteral("  ·  ") +
                                                      names[type] + "\n" + info.description,
                                                  matches);
                match->setData(Qt::UserRole, info.id);
                button->setIconSize(QSize(180, 84));
                button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                button->setMinimumHeight(124);
                button->setMinimumWidth(200);
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                grid->addWidget(button, at / 2, at % 2);
                ++at;
                connect(button, &QToolButton::clicked, this,
                        [this, id = info.id]
                        {
                            templateId = id;
                            accept();
                        });
            }
        scroll->setWidget(page);
        tabs->addTab(scroll, names[type]);
    }
    connect(search, &QLineEdit::textChanged, this,
            [=](const QString &text)
            {
                const auto words = text.simplified().split(' ', Qt::SkipEmptyParts);
                tabs->setVisible(words.isEmpty());
                QListWidgetItem *first = nullptr;
                for (int i = 0; i < matches->count(); ++i)
                {
                    auto *item = matches->item(i);
                    const bool found =
                        std::all_of(words.cbegin(), words.cend(), [item](const QString &word)
                                    { return item->text().contains(word, Qt::CaseInsensitive); });
                    item->setHidden(!found);
                    if (found && !first)
                        first = item;
                }
                matches->setCurrentItem(first);
                matches->setVisible(!words.isEmpty() && first);
                empty->setVisible(!words.isEmpty() && !first);
                if (first && !words.isEmpty())
                    matches->scrollToItem(first);
            });
    const auto choose = [this, matches](QListWidgetItem *item)
    {
        if (item && matches->isVisible() && !item->isHidden())
        {
            templateId = item->data(Qt::UserRole).toString();
            accept();
        }
    };
    connect(matches, &QListWidget::itemClicked, this, choose);
    connect(matches, &QListWidget::itemActivated, this, choose);
    connect(search, &QLineEdit::returnPressed, this, [=] { choose(matches->currentItem()); });
    auto *down = new QShortcut(QKeySequence(Qt::Key_Down), search);
    down->setContext(Qt::WidgetShortcut);
    connect(down, &QShortcut::activated, this,
            [matches]
            {
                if (matches->isVisible())
                    matches->setFocus();
            });
    search->setFocus();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
} // namespace lingya
