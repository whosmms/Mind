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
namespace
{
enum class Preview
{
    Scenario,
    Structure,
    Recent
};

bool isStructure(const QString &id)
{
    return id.startsWith(QStringLiteral("layout-"));
}

QPixmap renderPreview(const Project &p, Preview mode)
{
    const bool compact = mode != Preview::Scenario;
    const bool structure = mode == Preview::Structure;
    const int density = structure ? 2 : 1;
    QPixmap pixmap(240 * density, 112 * density);
    pixmap.setDevicePixelRatio(density);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (p.sheets.isEmpty())
        return {};
    const auto active = std::find_if(
        p.sheets.cbegin(), p.sheets.cend(), [&](const Sheet &s)
        { return std::visit([&](const auto &sheet) { return sheet.id == p.activeSheetId; }, s); });
    const auto &sheet = active == p.sheets.cend() ? p.sheets.first() : *active;
    if (compact)
    {
        painter.setPen(QPen(QColor("#CADDD3"), 2));
        painter.setBrush(QColor("#F0F7F3"));
        painter.drawRoundedRect(QRectF(2, 2, 236, 108), 16, 16);
    }
    QMap<ID, QPointF> points;
    QMap<ID, QString> titles;
    QVector<QPair<ID, ID>> edges;
    QVector<QLineF> schematic;
    ID root;
    if (const auto *tree = std::get_if<TreeSheet>(&sheet))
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
                for (const auto &n : TreeLayout::withManualPositions(*tree, *positions))
                    points[n.id] = {n.x, n.y};
        }
        if (tree->kind == "fishbone")
        {
            qreal tail = points[root].x() - 96;
            for (const auto &n : tree->nodes)
            {
                if (!n.parentId)
                    continue;
                if (!points.contains(n.id) || !points.contains(*n.parentId))
                    continue;
                const auto point = points.value(n.id);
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
                if (n.parentId && points.contains(n.id) && points.contains(*n.parentId))
                    edges.append({*n.parentId, n.id});
    }
    else if (const auto *flow = std::get_if<FlowSheet>(&sheet))
    {
        for (const auto &n : flow->nodes)
        {
            points[n.id] = n.position;
            titles.insert(n.id, n.title.simplified());
        }
        for (const auto &e : flow->edges)
        {
            if (!points.contains(e.sourceId) || !points.contains(e.targetId))
                continue;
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
    }
    else
    {
        painter.setPen(QPen(QColor("#DDE6DF"), 1));
        for (int x = 20; x < 230; x += 35)
            painter.drawLine(x, 8, x, 102);
        QVector<const Task *> visible;
        QDate first, last;
        for (const auto &task : p.tasks)
        {
            if (!task.startDate || !task.endDate)
                continue;
            visible.append(&task);
            if (!first.isValid() || *task.startDate < first)
                first = *task.startDate;
            if (!last.isValid() || *task.endDate > last)
                last = *task.endDate;
            if (!structure && visible.size() == 5)
                break;
        }
        const qreal unit = (compact ? 196.0 : 116.0) / qMax<qint64>(1, first.daysTo(last) + 1);
        const qreal rowHeight = structure ? 90.0 / qMax<qsizetype>(1, visible.size()) : 19.0;
        for (int i = 0; i < visible.size(); ++i)
        {
            painter.setBrush(QColor(i % 2 ? (structure ? "#6DA992" : "#DDF2E7") : "#247A62"));
            painter.setPen(Qt::NoPen);
            const auto &task = *visible.at(i);
            const qreal y = 10 + i * rowHeight;
            const qreal x = 16 + first.daysTo(*task.startDate) * unit;
            const qreal width = qMax(5.0, (task.startDate->daysTo(*task.endDate) + 1) * unit);
            if (task.milestone)
                painter.drawPolygon(
                    QPolygonF{{x, y + 6}, {x + 6, y}, {x + 12, y + 6}, {x + 6, y + 12}});
            else
                painter.drawRoundedRect(QRectF(x, y, width, 12), 3, 3);
            if (compact)
                continue;
            painter.setPen(QColor("#243A34"));
            painter.drawText(QRectF(144, y, 92, 14), Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(task.title, Qt::ElideRight, 92));
        }
        return pixmap;
    }
    if (mode == Preview::Recent && points.size() == 1)
    {
        // 单主题工程用纸页符号，保留留白，避免把一个节点拉伸到整张封面。
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#D4E6DD"));
        painter.drawRoundedRect(QRectF(96, 23, 56, 73), 8, 8);
        painter.setPen(QPen(QColor("#5D917C"), 2.5));
        painter.setBrush(Qt::white);
        painter.drawRoundedRect(QRectF(89, 16, 56, 73), 8, 8);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#247A62"));
        painter.drawRoundedRect(QRectF(99, 29, 30, 9), 4, 4);
        painter.setPen(QPen(QColor("#9FBFAF"), 3, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(100, 51), QPointF(133, 51));
        painter.drawLine(QPointF(100, 63), QPointF(121, 63));
        return pixmap;
    }
    QRectF bounds;
    for (const auto &point : points)
        bounds = bounds.united(QRectF(point - QPointF(45, 17), QSizeF(90, 34)));
    for (const auto &line : schematic)
        bounds = bounds.united(QRectF(line.p1(), line.p2()).normalized());
    auto scale = qMin(220.0 / qMax(1.0, bounds.width()), 92.0 / qMax(1.0, bounds.height()));
    if (compact)
        scale = qMin(scale, 0.85);
    painter.translate(120, 56);
    painter.scale(scale, scale);
    painter.translate(-bounds.center());
    painter.setPen(
        QPen(QColor(compact ? "#679481" : "#91B7A8"), qMax(2.0, (compact ? 2.4 : 1.0) / scale)));
    const auto *flow = std::get_if<FlowSheet>(&sheet);
    for (const auto &e : edges)
    {
        const QLineF line(points[e.first], points[e.second]);
        painter.drawLine(line);
        if (structure && flow && line.length() * scale > 20)
        {
            const QPointF direction = (line.p2() - line.p1()) / line.length();
            const QPointF normal(-direction.y(), direction.x());
            const QPointF tip = line.pointAt(0.58);
            const QPointF back = tip - direction * (4 / scale);
            painter.drawLine(tip, back + normal * (2.5 / scale));
            painter.drawLine(tip, back - normal * (2.5 / scale));
        }
    }
    for (const auto &line : schematic)
        painter.drawLine(line);
    for (auto it = points.cbegin(); it != points.cend(); ++it)
    {
        const QString role = flow ? flow->nodes.constFind(it.key())->role : QString();
        const bool accent = it.key() == root || (structure && (role == "start" || role == "end"));
        painter.setBrush(QColor(accent ? "#247A62" : "#DDF2E7"));
        painter.setPen(QPen(QColor("#247A62"), (compact ? 2.0 : 1.0) / scale));
        const QRectF card(it.value() - QPointF(40, 14), QSizeF(80, 28));
        if (compact && role == "decision")
            painter.drawPolygon(QPolygonF{{card.center().x(), card.top()},
                                          {card.right(), card.center().y()},
                                          {card.center().x(), card.bottom()},
                                          {card.left(), card.center().y()}});
        else
            painter.drawRoundedRect(card, 6, 6);
        if (!compact && scale >= 0.26)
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
    return pixmap;
}
} // namespace

QIcon TemplateGallery::preview(const QString &id)
{
    const auto result = TemplateLibrary::create(id);
    const auto *project = std::get_if<Project>(&result);
    return project ? QIcon(renderPreview(*project,
                                         isStructure(id) ? Preview::Structure : Preview::Scenario))
                   : QIcon{};
}

QIcon TemplateGallery::recentPreview(const Project &project)
{
    const auto pixmap = renderPreview(project, Preview::Recent);
    QIcon cover(pixmap);
    if (!pixmap.isNull())
        cover.addPixmap(pixmap, QIcon::Selected);
    return cover;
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
    caption->setProperty("pageNotice", true);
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
    auto entries = TemplateLibrary::entries();
    std::stable_partition(entries.begin(), entries.end(),
                          [](const auto &entry) { return isStructure(entry.id); });
    for (int type = 0; type < kinds.size(); ++type)
    {
        auto *scroll = new QScrollArea(tabs);
        scroll->setWidgetResizable(true);
        auto *page = new QWidget;
        auto *grid = new QGridLayout(page);
        grid->setAlignment(Qt::AlignTop);
        const auto structureCount =
            std::count_if(entries.cbegin(), entries.cend(), [&](const auto &info)
                          { return info.kind == kinds[type] && isStructure(info.id); });
        const int secondaryHeading = 1 + (structureCount + 2) / 3;
        for (int col = 0; col < 6; ++col)
            grid->setColumnStretch(col, 1);
        const auto addHeading = [&](int row, const QString &text)
        {
            auto *heading = new QLabel(text, page);
            QFont font = heading->font();
            font.setBold(true);
            heading->setFont(font);
            grid->addWidget(heading, row, 0, 1, 6);
        };
        addHeading(0, QStringLiteral("排版结构"));
        addHeading(secondaryHeading, QStringLiteral("更多模板"));
        int structureAt = 0, scenarioAt = 0;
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
                const bool structure = isStructure(info.id);
                button->setIconSize(structure ? QSize(144, 68) : QSize(180, 84));
                button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                button->ensurePolished();
                button->setMinimumHeight(
                    qMax(button->sizeHint().height(),
                         button->iconSize().height() + button->fontMetrics().height() + 32));
                button->setMinimumWidth(structure ? 120 : 200);
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                if (structure)
                {
                    grid->addWidget(button, 1 + structureAt / 3, (structureAt % 3) * 2, 1, 2);
                    ++structureAt;
                }
                else
                {
                    grid->addWidget(button, secondaryHeading + 1 + scenarioAt / 2,
                                    (scenarioAt % 2) * 3, 1, 3);
                    ++scenarioAt;
                }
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
