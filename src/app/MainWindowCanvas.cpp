#include "app/MainWindow.h"
#include "charts/GanttView.h"
#include "commands/CommandService.h"
#include "commands/FlowCommands.h"
#include "commands/ImageCommands.h"
#include "commands/NodeCommands.h"
#include "commands/TaskCommands.h"
#include "document/Fragment.h"
#include "document/ProjectDocument.h"
#include "domain/NodeShapes.h"
#include "domain/TitleRules.h"
#include "graphics/ActionIcon.h"
#include "graphics/NodeItem.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFocusEvent>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHash>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRubberBand>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlockFormat>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace lingya
{
namespace
{
NodeItem *owner(QGraphicsItem *hit)
{
    for (auto *item = hit; item; item = item->parentItem())
        if (auto *node = dynamic_cast<NodeItem *>(item))
            return node;
    return nullptr;
}
} // namespace

void MainWindow::toggleBranch(const ID &id)
{
    const auto *sheet = activeTreeSheet();
    if (!sheet || !sheet->nodes.contains(id))
        return;
    const ID nodeId = id;
    const ID sheetId = sheet->id;
    const bool collapsed = !sheet->nodes.value(nodeId).collapsed;
    m_multiSelection.clear();
    selectNode(nodeId);
    if (m_branchFocus && m_branchFocus->nodeId == nodeId)
        m_branchFocus.reset();
    const auto result = NodeCommands(m_commands, m_doc).setCollapsed(sheetId, nodeId, collapsed);
    if (const auto *error = std::get_if<AppError>(&result))
        statusBar()->showMessage(error->message, 6000);
}

void MainWindow::beginCanvasTitle(TitleEditKind kind, const ID &nodeId,
                                  const std::optional<QPointF> &position)
{
    if (!finishCanvasTitle(true))
    {
        return;
    }
    if (!m_nodeItems.contains(nodeId))
    {
        return;
    }
    const auto *tree = activeTreeSheet();
    const auto *flow = activeFlowSheet();
    if (!tree && (!flow || (kind != TitleEditKind::Rename && kind != TitleEditKind::FlowSuccessor)))
    {
        return;
    }
    const QString title = kind == TitleEditKind::Rename ? (tree ? tree->nodes.value(nodeId).title
                                                                : flow->nodes.value(nodeId).title)
                          : kind == TitleEditKind::FlowSuccessor ? QStringLiteral("处理")
                                                                 : QStringLiteral("未命名主题");
    const auto &project = m_doc->project();
    m_canvasTitleEdit =
        CanvasTitleEdit{kind, project.id, project.activeSheetId, nodeId, title, position};
    auto &edit = *m_canvasTitleEdit;
    ProjectDocument draft;
    draft.replaceProject(m_doc->snapshot());
    CommandService draftCommands(&draft);
    edit.previewId = nodeId;
    if (kind != TitleEditKind::Rename)
    {
        NodeCommands nodes(&draftCommands, &draft);
        const auto result = kind == TitleEditKind::FlowSuccessor
                                ? FlowCommands(&draftCommands, &draft)
                                      .addSuccessor(edit.sheetId, nodeId, *position, title)
                            : kind == TitleEditKind::Child
                                ? nodes.addChild(edit.sheetId, nodeId, title, position)
                                : nodes.addSibling(edit.sheetId, nodeId, title);
        if (const auto *error = std::get_if<AppError>(&result))
        {
            m_canvasTitleEdit.reset();
            statusBar()->showMessage(error->message, 7000);
            return;
        }
        edit.previewId = std::get<ID>(result);
    }
    for (const auto &sheet : draft.project().sheets)
        if (std::visit([&](const auto &s) { return s.id == edit.sheetId; }, sheet))
            edit.preview = sheet;
    rebuildCanvas();
    if (auto *item = m_nodeItems.value(edit.previewId))
        m_view->ensureVisible(item, qCeil(32 * m_view->transform().m11()) + 12, 16);
    auto *editor = new QPlainTextEdit(m_view->viewport());
    m_canvasTitleEditor = editor;
    editor->setObjectName("canvasTitleEditor");
    editor->setAccessibleName(kind == TitleEditKind::Rename ? QStringLiteral("编辑主题标题")
                                                            : QStringLiteral("新主题标题"));
    editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor->document()->setDocumentMargin(0);
    auto option = editor->document()->defaultTextOption();
    option.setAlignment(Qt::AlignHCenter);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    editor->document()->setDefaultTextOption(option);
    editor->setTabChangesFocus(false);
    editor->setPlainText(title);
    connect(editor, &QPlainTextEdit::textChanged, this,
            [this, editor]
            {
                if (!m_canvasTitleEdit || !m_canvasTitleEdit->preview)
                    return;
                auto &edit = *m_canvasTitleEdit;
                const auto text = editor->toPlainText();
                if (auto *tree = std::get_if<TreeSheet>(&*edit.preview))
                    tree->nodes[edit.previewId].title = text;
                if (auto *flow = std::get_if<FlowSheet>(&*edit.preview))
                    flow->nodes[edit.previewId].title = text;
                const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
                rebuildCanvas();
                placeCanvasTitleEditor();
            });
    editor->installEventFilter(this);
    placeCanvasTitleEditor();
    editor->show();
    editor->setFocus(Qt::OtherFocusReason);
    editor->selectAll();
    statusBar()->showMessage(QStringLiteral("点击外部或按 Enter 确认，点 + 继续添加，Esc 取消"),
                             5000);
}

void MainWindow::placeCanvasTitleEditor()
{
    if (!m_canvasTitleEdit || !m_canvasTitleEditor)
    {
        return;
    }
    const auto &edit = *m_canvasTitleEdit;
    const auto *node = m_nodeItems.value(edit.previewId);
    if (!node || edit.sheetId != m_doc->project().activeSheetId)
        return;
    const qreal scale = m_view->transform().m11();
    auto font = node->titleFont();
    font.setPixelSize(qMax(1, qRound(font.pixelSize() * scale)));
    if (m_canvasTitleEditor->font() != font)
        m_canvasTitleEditor->setFont(font);
    const auto style = node->nodeStyle();
    auto family = font.family();
    family.replace('\\', QStringLiteral("\\\\")).replace('"', QStringLiteral("\\\""));
    family.remove('\n');
    family.remove('\r');
    const auto css =
        QStringLiteral(
            "QPlainTextEdit#canvasTitleEditor {background:%1;color:%2;"
            "border:0;padding:0;margin:0;font-family:\"%3\";font-size:%4px;font-weight:%5;}")
            .arg(style.fill, style.color, family)
            .arg(font.pixelSize())
            .arg(int(font.weight()));
    if (m_canvasTitleEditor->styleSheet() != css)
    {
        m_canvasTitleEditor->setStyleSheet(css);
        m_canvasTitleEditor->document()->setDefaultFont(font);
    }
    const auto bounds = m_view->mapFromScene(node->mapToScene(node->textRect())).boundingRect();
    const int height = qMax(bounds.height(), QFontMetrics(font).height() + 3);
    m_canvasTitleEditor->setGeometry(bounds.x() - 1, bounds.center().y() - height / 2,
                                     bounds.width() + 3, height);
}

bool MainWindow::finishCanvasTitle(bool accept, bool focusCanvas, ID *createdId)
{
    if (createdId)
        createdId->clear();
    if (!m_canvasTitleEdit || !m_canvasTitleEditor)
    {
        return true;
    }
    const auto edit = *m_canvasTitleEdit;
    const QPointer<QPlainTextEdit> editor = m_canvasTitleEditor;
    if (accept && m_canvasTitlePreedit)
    {
        return false;
    }
    m_canvasTitleEdit.reset();
    m_canvasTitleEditor.clear();
    m_canvasTitlePreedit = false;
    ID created;
    if (accept && edit.projectId == m_doc->project().id &&
        edit.sheetId == m_doc->project().activeSheetId)
    {
        const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
        const QString title = editor->toPlainText();
        std::optional<AppError> error;
        if (edit.kind == TitleEditKind::Rename)
        {
            std::variant<bool, AppError> result = true;
            if (title != edit.initial && activeFlowSheet())
            {
                FlowNodePatch patch;
                patch.title = title;
                result =
                    FlowCommands(m_commands, m_doc).updateNode(edit.sheetId, edit.nodeId, patch);
            }
            else if (title != edit.initial)
            {
                result =
                    TaskCommands(m_commands, m_doc).renameNode(edit.sheetId, edit.nodeId, title);
            }
            if (const auto *failure = std::get_if<AppError>(&result))
            {
                error = *failure;
            }
        }
        else
        {
            NodeCommands nodes(m_commands, m_doc);
            const auto result =
                edit.kind == TitleEditKind::FlowSuccessor
                    ? FlowCommands(m_commands, m_doc)
                          .addSuccessor(edit.sheetId, edit.nodeId, *edit.position, title)
                : edit.kind == TitleEditKind::Child
                    ? nodes.addChild(edit.sheetId, edit.nodeId, title, edit.position)
                    : nodes.addSibling(edit.sheetId, edit.nodeId, title);
            if (const auto *failure = std::get_if<AppError>(&result))
            {
                error = *failure;
            }
            else
            {
                created = std::get<ID>(result);
            }
        }
        if (error)
        {
            m_canvasTitleEdit = edit;
            m_canvasTitleEditor = editor;
            statusBar()->showMessage(error->message, 8000);
            if (focusCanvas)
            {
                editor->setFocus();
            }
            return false;
        }
    }
    editor->hide();
    editor->deleteLater();
    rebuildCanvas();
    if (createdId)
        *createdId = created;
    if (!created.isEmpty() && (focusCanvas || m_selectedNodeId == edit.nodeId))
    {
        selectNewNode(created);
    }
    if (focusCanvas)
    {
        m_view->setFocus(Qt::OtherFocusReason);
    }
    return true;
}

bool MainWindow::handleCanvasTitleEvent(QObject *watched, QEvent *event)
{
    if (m_canvasTitleEdit && watched == m_view->viewport() &&
        event->type() == QEvent::MouseButtonPress)
    {
        // 在按下时先解析预览命中位置。提交会替换临时节点，旧图元和临时 ID 不能再用。
        const auto *mouse = static_cast<QMouseEvent *>(event);
        auto *hit = m_view->itemAt(mouse->position().toPoint());
        auto *node = owner(hit);
        const bool append = mouse->button() == Qt::LeftButton && node &&
                            hit->data(0x21C5).isValid() &&
                            node->nodeId() == m_canvasTitleEdit->previewId &&
                            m_canvasTitleEdit->kind != TitleEditKind::Rename;
        ID created;
        if (!finishCanvasTitle(true, false, &created))
        {
            if (m_canvasTitleEditor)
                m_canvasTitleEditor->setFocus();
            return true;
        }
        if (append)
        {
            if (!created.isEmpty())
                quickAddNode(created);
            return true;
        }
    }
    if (watched != m_canvasTitleEditor || !m_canvasTitleEdit)
    {
        return false;
    }
    if (event->type() == QEvent::InputMethod)
    {
        m_canvasTitlePreedit = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
    }
    if (event->type() == QEvent::FocusOut)
    {
        const auto reason = static_cast<QFocusEvent *>(event)->reason();
        if (reason != Qt::ActiveWindowFocusReason && reason != Qt::PopupFocusReason)
        {
            const QPointer<QPlainTextEdit> editor = m_canvasTitleEditor;
            QTimer::singleShot(
                0, this,
                [this, editor]
                {
                    if (editor && editor == m_canvasTitleEditor && !editor->hasFocus())
                    {
                        finishCanvasTitle(true);
                    }
                });
        }
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride)
    {
        return false;
    }
    const auto *key = static_cast<QKeyEvent *>(event);
    const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
    const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    const bool editingKey = enter || key->key() == Qt::Key_Escape || key->key() == Qt::Key_Tab ||
                            key->key() == Qt::Key_F2 || key->key() == Qt::Key_Delete ||
                            key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
                            key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Cut) ||
                            key->matches(QKeySequence::Paste);
    if (event->type() == QEvent::ShortcutOverride && editingKey)
    {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress)
    {
        if (enter && (modifiers == Qt::NoModifier || m_canvasTitlePreedit))
        {
            finishCanvasTitle(true, true);
            return true;
        }
        if (key->key() == Qt::Key_Escape)
        {
            if (!m_canvasTitlePreedit)
            {
                finishCanvasTitle(false, true);
            }
            return true;
        }
        return key->key() == Qt::Key_Tab || key->key() == Qt::Key_F2;
    }
    return false;
}

bool MainWindow::navigateCanvas(int key)
{
    const auto *sheet = activeTreeSheet();
    if (!sheet || !sheet->nodes.contains(m_selectedNodeId))
    {
        return false;
    }
    const auto &current = sheet->nodes.constFind(m_selectedNodeId).value();
    ID target;
    if (key == Qt::Key_Left)
    {
        target = current.parentId.value_or(ID{});
    }
    else if (key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down)
    {
        const auto parent = key == Qt::Key_Right ? std::optional<ID>(current.id) : current.parentId;
        QVector<QPair<int, ID>> siblings;
        if (parent)
        {
            for (const auto &node : sheet->nodes)
            {
                if (node.parentId == parent)
                {
                    siblings.append({node.order, node.id});
                }
            }
        }
        std::sort(siblings.begin(), siblings.end());
        if (key == Qt::Key_Right && !siblings.isEmpty())
        {
            target = siblings.first().second;
        }
        else if (key != Qt::Key_Right)
        {
            const auto currentIndex = siblings.indexOf({current.order, current.id});
            const auto next = currentIndex + (key == Qt::Key_Up ? -1 : 1);
            if (currentIndex >= 0 && next >= 0 && next < siblings.size())
            {
                target = siblings.at(next).second;
            }
        }
    }
    else
    {
        return false;
    }
    if (!target.isEmpty())
    {
        m_multiSelection.clear();
        selectNode(target);
    }
    return true;
}

bool MainWindow::handleCanvasGesture(QObject *watched, QEvent *event)
{
    if (watched != m_view && watched != m_view->viewport())
    {
        return false;
    }
    const auto type = event->type();
    if (type == QEvent::Resize)
    {
        placeCanvasTitleEditor();
    }
    if (type == QEvent::KeyPress || type == QEvent::KeyRelease || type == QEvent::ShortcutOverride)
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if (m_foldAction && m_foldAction->isEnabled() && !m_canvasTitleEdit &&
            m_foldAction->shortcuts().contains(QKeySequence(key->keyCombination())))
        {
            if (type == QEvent::ShortcutOverride)
                event->accept();
            if (type == QEvent::KeyPress && !key->isAutoRepeat())
                m_foldAction->trigger();
            return true;
        }
        if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier)
        {
            if (type == QEvent::ShortcutOverride)
            {
                event->accept();
            }
            else if (!key->isAutoRepeat())
            {
                if (type == QEvent::KeyPress)
                {
                    m_spaceHeld = true;
                    m_spacePanned = false;
                }
                else if (m_spaceHeld)
                {
                    m_spaceHeld = false;
                    if (!m_spacePanned)
                    {
                        renameSelectedNode();
                    }
                }
            }
            return true;
        }
        if (type == QEvent::KeyPress && key->key() == Qt::Key_Escape &&
            (m_boxSelecting || m_panButton != Qt::NoButton))
        {
            m_boxSelecting = false;
            if (m_selectionBand)
            {
                m_selectionBand->hide();
            }
            if (m_panButton != Qt::NoButton)
            {
                m_panButton = Qt::NoButton;
                m_view->viewport()->unsetCursor();
                m_view->horizontalScrollBar()->setValue(m_scrollStart.x());
                m_view->verticalScrollBar()->setValue(m_scrollStart.y());
            }
            return true;
        }
    }
    if (type == QEvent::FocusOut)
    {
        m_spaceHeld = false;
    }
    if (watched != m_view->viewport() ||
        (type != QEvent::MouseButtonPress && type != QEvent::MouseMove &&
         type != QEvent::MouseButtonRelease))
    {
        return false;
    }
    const auto *mouse = static_cast<QMouseEvent *>(event);
    const QPoint at = mouse->position().toPoint();
    auto *horizontal = m_view->horizontalScrollBar();
    auto *vertical = m_view->verticalScrollBar();
    if (type == QEvent::MouseButtonPress &&
        (mouse->button() == Qt::MiddleButton || (m_spaceHeld && mouse->button() == Qt::LeftButton)))
    {
        m_boxSelecting = false;
        if (m_selectionBand)
        {
            m_selectionBand->hide();
        }
        m_view->setFocus();
        m_spacePanned = m_spaceHeld;
        m_gestureStart = at;
        m_scrollStart = {horizontal->value(), vertical->value()};
        m_panButton = mouse->button();
        m_view->viewport()->setCursor(Qt::ClosedHandCursor);
        return true;
    }
    if (m_panButton != Qt::NoButton)
    {
        if (type == QEvent::MouseMove && mouse->buttons().testFlag(m_panButton))
        {
            const QPoint value = m_scrollStart + m_gestureStart - at;
            horizontal->setValue(value.x());
            vertical->setValue(value.y());
        }
        else if (type == QEvent::MouseMove || mouse->button() == m_panButton)
        {
            m_panButton = Qt::NoButton;
            m_view->viewport()->unsetCursor();
        }
        return true;
    }
    if (type == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton &&
        (activeTreeSheet() || activeFlowSheet()))
    {
        auto *hit = m_view->itemAt(at);
        bool image = false;
        for (auto *item = hit; item; item = item->parentItem())
            image |= item->data(0x21C6).isValid() || item->data(0x21C1).isValid();
        if (!owner(hit) && !image && m_flowPendingNodeId.isEmpty())
        {
            m_view->setFocus();
            m_pendingRelation.clear();
            m_selectedImageId.clear();
            m_boxSelecting = true;
            m_gestureStart = at;
            return true;
        }
    }
    if (!m_boxSelecting)
    {
        return false;
    }
    const QRect box = QRect(m_gestureStart, at).normalized();
    const bool moved = (at - m_gestureStart).manhattanLength() >= QApplication::startDragDistance();
    if (type == QEvent::MouseMove && mouse->buttons().testFlag(Qt::LeftButton))
    {
        if (moved)
        {
            if (!m_selectionBand)
            {
                m_selectionBand = new QRubberBand(QRubberBand::Rectangle, m_view->viewport());
            }
            m_selectionBand->setGeometry(box);
            m_selectionBand->show();
        }
        return true;
    }
    m_boxSelecting = false;
    if (m_selectionBand)
    {
        m_selectionBand->hide();
    }
    if (type == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton)
    {
        const bool add = mouse->modifiers().testFlag(Qt::ControlModifier);
        if (!add)
        {
            m_multiSelection.clear();
        }
        else if (!m_selectedNodeId.isEmpty())
        {
            m_multiSelection.insert(m_selectedNodeId);
        }
        if (moved)
        {
            QPainterPath selection;
            selection.addRect(m_view->mapToScene(box).boundingRect());
            for (const auto *node : m_nodeItems)
            {
                if (node->mapToScene(node->shape()).intersects(selection))
                {
                    m_multiSelection.insert(node->nodeId());
                }
            }
            if (!m_multiSelection.contains(m_selectedNodeId))
            {
                m_selectedNodeId.clear();
                for (const auto *node : m_nodeItems)
                {
                    if (m_multiSelection.contains(node->nodeId()))
                    {
                        m_selectedNodeId = node->nodeId();
                        break;
                    }
                }
            }
        }
        if (!m_selectedNodeId.isEmpty())
        {
            const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
            selectNode(m_selectedNodeId);
        }
        else
        {
            syncCanvasSelection();
        }
    }
    return true;
}

QSet<ID> MainWindow::branchIds(const TreeSheet &sheet, const ID &id)
{
    QMultiHash<ID, ID> children;
    for (const auto &node : sheet.nodes)
        if (node.parentId)
            children.insert(*node.parentId, node.id);
    QSet<ID> ids{id};
    QVector<ID> pending{id};
    for (int at = 0; at < pending.size(); ++at)
    {
        const auto range = children.equal_range(pending.at(at));
        for (auto it = range.first; it != range.second; ++it)
            if (!ids.contains(it.value()))
            {
                ids.insert(it.value());
                pending.append(it.value());
            }
    }
    return ids;
}

void MainWindow::addBranchLearningActions(QMenu &menu, const ID &rootId)
{
    menu.addAction(QStringLiteral("复习此分支"), this,
                   [this, rootId]
                   {
                       const auto *tree = activeTreeSheet();
                       if (tree && tree->nodes.contains(rootId))
                           manageReviewCards({}, ReviewScope{tree->id, branchIds(*tree, rootId),
                                                             tree->nodes.value(rootId).title});
                   })
        ->setObjectName("reviewBranch");
    menu.addAction(QStringLiteral("把分支整理为文字稿"), this,
                   [this, rootId] { createDraftFromBranch(rootId); })
        ->setObjectName("draftFromBranch");
}

namespace
{
std::variant<Fragment, QString> outlineFragment(const QString &text, QTreeWidget *preview)
{
    preview->clear();
    if (text.size() > Limits::kMaxFileBytes)
        return QStringLiteral("大纲文本过长，请分批添加。");

    struct Line
    {
        int indent;
        ID id;
        QTreeWidgetItem *item;
    };
    static const QRegularExpression marker(QStringLiteral(R"(^(?:[-+*]|[0-9]+[.)])[ \t]+)"));
    QVector<Line> ancestors;
    QHash<ID, int> siblingCounts;
    Fragment fragment;
    const auto lines = QStringView(text).split(u'\n');
    for (qsizetype index = 0; index < lines.size(); ++index)
    {
        const auto line = lines.at(index);
        auto title = line.trimmed().toString();
        if (title.isEmpty())
            continue;
        const auto bullet = marker.match(title);
        if (bullet.hasMatch())
            title.remove(0, bullet.capturedLength());
        if (TitleRules::exceedsTitleLimit(title))
            return QStringLiteral("第 %1 行的主题超过 %2 个字符。")
                .arg(index + 1)
                .arg(Limits::kTitleMaxChars);
        if (fragment.nodes.size() >= Limits::kMaxNodes)
            return QStringLiteral("一次最多导入 %1 个主题。").arg(Limits::kMaxNodes);

        int indent = 0;
        for (const auto character : line)
        {
            if (character == u' ')
                ++indent;
            else if (character == u'\t')
                indent += 4 - indent % 4;
            else
                break;
        }
        while (!ancestors.isEmpty() && ancestors.back().indent >= indent)
            ancestors.removeLast();

        TreeNode node;
        node.id = QString::number(index);
        node.title = title;
        auto *row = new QTreeWidgetItem;
        if (ancestors.isEmpty())
        {
            fragment.rootIds.append(node.id);
            preview->addTopLevelItem(row);
        }
        else
        {
            node.parentId = ancestors.back().id;
            ancestors.back().item->addChild(row);
        }
        node.order = siblingCounts[node.parentId.value_or(ID{})]++;
        row->setText(0, title);
        row->setToolTip(0, title);
        ancestors.append({indent, node.id, row});
        fragment.nodes.insert(node.id, node);
    }
    preview->expandAll();
    return fragment;
}
} // namespace

void MainWindow::pasteOutlineAsChildren()
{
    const auto *tree = activeTreeSheet();
    if (!tree || !tree->nodes.contains(m_selectedNodeId))
        return;
    const auto sheetId = tree->id;
    const auto parentId = m_selectedNodeId;
    QDialog dialog(this);
    dialog.setObjectName("pasteOutlineDialog");
    dialog.setWindowTitle(QStringLiteral("粘贴大纲为子主题"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(
        QStringLiteral("将主题加入「%1」。每行一个主题，缩进表示子层级，也可粘贴 Markdown 列表。")
            .arg(tree->nodes.value(parentId).title),
        &dialog);
    hint->setTextFormat(Qt::PlainText);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *input = new QPlainTextEdit(&dialog);
    input->setObjectName("outlinePasteText");
    input->setPlaceholderText(QStringLiteral("阶段一\n    准备材料\n    核对清单\n阶段二"));
    if (const auto *mime = QApplication::clipboard()->mimeData(); mime && mime->hasText())
        input->setPlainText(mime->text());
    layout->addWidget(input, 1);
    auto *preview = new QTreeWidget(&dialog);
    preview->setObjectName("outlinePastePreview");
    preview->setHeaderLabel(QStringLiteral("导入预览"));
    layout->addWidget(preview, 1);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    auto *add = buttons->addButton(QStringLiteral("加入导图"), QDialogButtonBox::AcceptRole);
    add->setObjectName("applyOutlinePaste");
    layout->addWidget(buttons);
    Fragment fragment;
    const auto refresh = [&]
    {
        auto result = outlineFragment(input->toPlainText(), preview);
        if (const auto *error = std::get_if<QString>(&result))
        {
            preview->clear();
            add->setEnabled(false);
            status->setText(*error);
            return;
        }
        fragment = std::move(std::get<Fragment>(result));
        add->setEnabled(!fragment.isEmpty());
        status->setText(
            fragment.isEmpty()
                ? QStringLiteral("请粘贴或输入大纲。")
                : QStringLiteral("共 %1 个主题。可一次撤回。").arg(fragment.nodes.size()));
    };
    connect(input, &QPlainTextEdit::textChanged, &dialog, refresh);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog,
            [&]
            {
                const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
                const auto result =
                    NodeCommands(m_commands, m_doc).pasteFragment(sheetId, parentId, fragment);
                if (const auto *error = std::get_if<AppError>(&result))
                {
                    status->setText(error->message);
                    return;
                }
                selectNewNode(std::get<ID>(result));
                dialog.accept();
            });
    refresh();
    dialog.resize(580, 540);
    dialog.exec();
}

void MainWindow::focusBranch()
{
    const auto *tree = activeTreeSheet();
    if (!tree || !tree->nodes.contains(m_selectedNodeId))
        return;
    if (!m_branchFocus)
        m_branchFocus = BranchFocus{
            tree->id,
            m_selectedNodeId,
            m_selectedNodeId,
            m_view->transform(),
            m_view->mapToScene(m_view->viewport()->rect().center()),
            m_scene->sceneRect(),
            {m_view->horizontalScrollBar()->value(), m_view->verticalScrollBar()->value()}};
    else
        m_branchFocus->nodeId = m_selectedNodeId;
    const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
    rebuildCanvas();
    fitCanvas();
    statusBar()->showMessage(QStringLiteral("正在专注分支。按 Esc 返回原视口。"), 5000);
}

void MainWindow::exitBranchFocus()
{
    if (!m_branchFocus)
        return;
    const auto focus = *m_branchFocus;
    m_branchFocus.reset();
    const auto *tree = activeTreeSheet();
    if (!tree || tree->id != focus.sheetId)
    {
        updateEditorChrome();
        return;
    }
    const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
    if (tree->nodes.contains(focus.originalSelection))
        selectNode(focus.originalSelection);
    rebuildCanvas();
    m_view->setTransform(focus.transform);
    const auto bounds =
        focus.sceneRect.united(m_scene->itemsBoundingRect().adjusted(-80, -80, 80, 80));
    m_scene->setSceneRect(bounds);
    if (bounds == focus.sceneRect)
    {
        m_view->horizontalScrollBar()->setValue(focus.scrollBars.x());
        m_view->verticalScrollBar()->setValue(focus.scrollBars.y());
    }
    else
        m_view->centerOn(focus.center);
    updateEditorChrome();
}

QRectF MainWindow::focusedBranchBounds() const
{
    const auto *tree = activeTreeSheet();
    if (!m_branchFocus || !tree || tree->id != m_branchFocus->sheetId)
        return {};
    QRectF bounds;
    for (const auto &id : branchIds(*tree, m_branchFocus->nodeId))
        if (const auto *node = m_nodeItems.value(id))
            bounds = bounds.united(node->sceneBoundingRect());
    return bounds;
}

void MainWindow::applyBranchFocus(const TreeSheet &sheet)
{
    const bool focused = m_branchFocus && sheet.id == m_branchFocus->sheetId;
    const auto branch = focused ? branchIds(sheet, m_branchFocus->nodeId) : QSet<ID>{};
    QSet<ID> decorations;
    if (focused)
    {
        for (const auto &relation : sheet.relations)
            if (branch.contains(relation.sourceId) && branch.contains(relation.targetId))
                decorations.insert(relation.id);
        for (const auto &annotation : sheet.annotations)
            if (std::all_of(annotation.memberIds.cbegin(), annotation.memberIds.cend(),
                            [&branch](const ID &id) { return branch.contains(id); }))
                decorations.insert(annotation.id);
    }
    for (auto *item : m_scene->items())
    {
        if (item->parentItem())
            continue;
        const auto *node = dynamic_cast<NodeItem *>(item);
        const bool inBranch = node ? branch.contains(node->nodeId())
                                   : branch.contains(item->data(kTreeEdgeParentRole).toString()) ||
                                         decorations.contains(item->data(1).toString());
        item->setOpacity(!focused || inBranch ? 1.0 : 0.25);
    }
    auto muted = m_outline->palette().color(QPalette::Text);
    muted.setAlphaF(0.45);
    for (QTreeWidgetItemIterator it(m_outline); *it; ++it)
        (*it)->setForeground(0, focused && !branch.contains((*it)->data(0, Qt::UserRole).toString())
                                    ? QBrush(muted)
                                    : QBrush());
}

void MainWindow::drawTreeLinks(const TreeSheet &display)
{
    QList<QGraphicsItem *> old;
    QMap<ID, QGraphicsPathItem *> edges;
    for (auto *item : m_scene->items())
    {
        if (item->parentItem() || dynamic_cast<NodeItem *>(item))
            continue;
        if (item->data(kTreeEdgeParentRole).isValid() && item->data(2).isValid())
            edges.insert(item->data(2).toString(), static_cast<QGraphicsPathItem *>(item));
        else
            old.append(item);
    }
    qDeleteAll(old);
    const bool fishbone = display.kind == "fishbone";
    if (fishbone)
        addFishboneEdges(display);
    for (auto it = m_nodeItems.constBegin(); !fishbone && it != m_nodeItems.constEnd(); ++it)
    {
        const auto parentId = display.nodes.value(it.key()).parentId;
        if (!parentId.has_value() || !m_nodeItems.contains(*parentId))
            continue;
        const NodeItem *parent = m_nodeItems.value(*parentId);
        const NodeItem *child = it.value();
        const auto delta = child->pos() - parent->pos();
        const bool vertical = std::abs(delta.y()) > std::abs(delta.x());
        const bool right = delta.x() >= 0, down = delta.y() >= 0;
        const QPointF start = vertical
                                  ? parent->mapToScene(QPointF(0, down ? parent->nodeRect().bottom()
                                                                       : parent->nodeRect().top()))
                                  : parent->mapToScene(parent->horizontalAnchor(right));
        const QPointF end = vertical
                                ? child->mapToScene(QPointF(0, down ? child->nodeRect().top()
                                                                    : child->nodeRect().bottom()))
                                : child->mapToScene(child->horizontalAnchor(!right));
        QPainterPath path(start);
        if (vertical)
        {
            const auto middle = (start.y() + end.y()) / 2;
            path.cubicTo(QPointF(start.x(), middle), QPointF(end.x(), middle), end);
        }
        else
        {
            const auto middle = (start.x() + end.x()) / 2;
            path.cubicTo(QPointF(middle, start.y()), QPointF(middle, end.y()), end);
        }
        QPen edgePen(QColor(display.defaultEdgeStyle.color), display.defaultEdgeStyle.width);
        if (display.defaultEdgeStyle.dashed)
            edgePen.setStyle(Qt::DashLine);
        auto *edge = edges.take(it.key());
        if (!edge)
            edge = m_scene->addPath(path, edgePen);
        else
        {
            if (edge->path() != path)
                edge->setPath(path);
            if (edge->pen() != edgePen)
                edge->setPen(edgePen);
        }
        edge->setData(2, it.key());
        edge->setZValue(-1);
        edge->setAcceptedMouseButtons(Qt::NoButton);
        edge->setData(kTreeEdgeParentRole, *parentId);
    }
    qDeleteAll(edges);
    addDecorations(display);
    drawCanvasImages();
    applyBranchFocus(display);
}
void MainWindow::cancelTreeDrag()
{
    if (m_treeDragOrigins.isEmpty() && m_dragNodeId.isEmpty())
        return;
    for (auto it = m_treeDragOrigins.cbegin(); it != m_treeDragOrigins.cend(); ++it)
        if (auto *item = m_nodeItems.value(it.key()))
            item->setPos(it.value());
    m_treeDragOrigins.clear();
    m_dragNodeId.clear();
    if (const auto *tree = activeTreeSheet())
        drawTreeLinks(*tree);
}
void MainWindow::resetTreeLayout()
{
    if (const auto *tree = activeTreeSheet())
    {
        const auto result = NodeCommands(m_commands, m_doc).resetPositions(tree->id);
        if (const auto *error = std::get_if<AppError>(&result))
            statusBar()->showMessage(error->message, 8000);
    }
}

QPointF MainWindow::alignTreeDrag(const QPointF &offset, bool preview)
{
    const QPointF origin = m_treeDragOrigins.value(m_dragNodeId);
    QPointF target = origin + offset;
    const qreal tolerance = 7.0 / m_view->transform().m11();
    qreal distanceX = tolerance;
    qreal distanceY = tolerance;
    for (auto it = m_nodeItems.cbegin(); it != m_nodeItems.cend(); ++it)
    {
        if (m_treeDragOrigins.contains(it.key()))
            continue;
        const QPointF candidate = it.value()->pos();
        const QPointF gap = candidate - (origin + offset);
        if (qAbs(gap.x()) < distanceX)
        {
            distanceX = qAbs(gap.x());
            target.setX(candidate.x());
        }
        if (qAbs(gap.y()) < distanceY)
        {
            distanceY = qAbs(gap.y());
            target.setY(candidate.y());
        }
    }
    if (preview)
    {
        const QRectF visible = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
        QPen pen(QColor("#247A62"), 1, Qt::DashLine);
        pen.setCosmetic(true);
        const auto guide = [&](const QLineF &axis)
        {
            auto *line = m_scene->addLine(axis, pen);
            line->setData(0x21C0, true);
            line->setZValue(8);
            line->setAcceptedMouseButtons(Qt::NoButton);
        };
        if (distanceX < tolerance)
            guide(QLineF(target.x(), visible.top(), target.x(), visible.bottom()));
        if (distanceY < tolerance)
            guide(QLineF(visible.left(), target.y(), visible.right(), target.y()));
    }
    return target - origin;
}

bool MainWindow::handleTreeCanvasEvent(QObject *watched, QEvent *event)
{
    if (!activeTreeSheet())
        return false;
    if ((watched == m_view || watched == m_view->viewport()) && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && !m_pendingRelation.isEmpty())
    {
        m_pendingRelation.clear();
        statusBar()->showMessage(QStringLiteral("已取消关系线"));
        return true;
    }
    if ((watched == m_view || watched == m_view->viewport()) && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && !m_dragNodeId.isEmpty())
    {
        cancelTreeDrag();
        return true;
    }
    if (watched != m_view->viewport())
        return false;
    const auto *sheet = activeTreeSheet();
    if (event->type() == QEvent::Leave)
    {
        cancelTreeDrag();
        return false;
    }
    if (event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && !m_dragNodeId.isEmpty())
    {
        cancelTreeDrag();
        return true;
    }
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick &&
        type != QEvent::MouseMove && type != QEvent::MouseButtonRelease)
        return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    const auto position = m_view->mapToScene(mouse->position().toPoint());
    auto *hit = m_view->itemAt(mouse->position().toPoint());
    if ((type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) &&
        mouse->button() == Qt::LeftButton)
    {
        cancelTreeDrag();
        hit = m_view->itemAt(mouse->position().toPoint());
        if (hit && hit->data(kTaskBadgeRole).isValid())
        {
            editTask(hit->data(kTaskBadgeRole).toString());
            return true;
        }
        if (auto *node = owner(hit))
        {
            const auto id = node->nodeId();
            for (auto *part = hit; part; part = part->parentItem())
                if (part->data(NodeItem::kFoldRole).isValid())
                {
                    if (type == QEvent::MouseButtonPress)
                        toggleBranch(id);
                    return true;
                }
            bool plus = false;
            for (auto *ancestor = hit; ancestor; ancestor = ancestor->parentItem())
                plus |= ancestor->data(0x21C5).isValid();
            if (plus)
            {
                m_pendingRelation.clear();
                quickAddNode(id);
                return true;
            }
            if (!m_pendingRelation.isEmpty())
            {
                const auto source = m_pendingRelation;
                m_pendingRelation.clear();
                const auto result =
                    NodeCommands(m_commands, m_doc).addRelation(sheet->id, source, id, {});
                if (const auto *error = std::get_if<AppError>(&result))
                    statusBar()->showMessage(error->message, 8000);
                return true;
            }
            if (mouse->modifiers().testFlag(Qt::ControlModifier))
            {
                if (m_multiSelection.isEmpty() && sheet->nodes.contains(m_selectedNodeId))
                    m_multiSelection.insert(m_selectedNodeId);
                if (m_multiSelection.contains(id))
                    m_multiSelection.remove(id);
                else
                    m_multiSelection.insert(id);
                m_selectedNodeId = m_multiSelection.isEmpty() ? ID{} : *m_multiSelection.cbegin();
                syncCanvasSelection();
                return true;
            }
            m_multiSelection.clear();
            {
                const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
                selectNode(id);
            }
            m_view->setFocus();
            if (type == QEvent::MouseButtonDblClick)
            {
                renameSelectedNode();
                return true;
            }
            m_dragNodeId = id;
            m_dragStart = mouse->position().toPoint();
            m_treePressScene = position;
            m_treeStructuralDrag =
                sheet->kind == "fishbone" || mouse->modifiers().testFlag(Qt::AltModifier);
            for (const auto &child : branchIds(*sheet, id))
                if (auto *item = m_nodeItems.value(child))
                    m_treeDragOrigins[child] = item->pos();
            return true;
        }
    }
    if (type == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton && !owner(hit))
    {
        m_pendingRelation.clear();
        m_multiSelection.clear();
        syncCanvasSelection();
    }
    if (type == QEvent::MouseMove && !m_dragNodeId.isEmpty())
    {
        if (!(mouse->buttons() & Qt::LeftButton))
        {
            cancelTreeDrag();
            return true;
        }
        if ((mouse->position().toPoint() - m_dragStart).manhattanLength() <
            QApplication::startDragDistance())
            return true;
        if (!m_treeStructuralDrag)
        {
            const auto raw = position - m_treePressScene;
            const bool snap = !mouse->modifiers().testFlag(Qt::ShiftModifier);
            const auto delta = snap ? alignTreeDrag(raw, false) : raw;
            for (auto it = m_treeDragOrigins.cbegin(); it != m_treeDragOrigins.cend(); ++it)
                if (auto *item = m_nodeItems.value(it.key()))
                    item->setPos(it.value() + delta);
            drawTreeLinks(*sheet);
            if (snap)
                alignTreeDrag(raw, true);
        }
        statusBar()->showMessage(m_treeStructuralDrag
                                     ? QStringLiteral("松开到另一个主题上改变父级，Esc取消")
                                     : QStringLiteral("自由移动整支 · Shift 暂停吸附 · Esc 取消"));
        return true;
    }
    if (type == QEvent::MouseButtonRelease && !m_dragNodeId.isEmpty())
    {
        const auto id = m_dragNodeId;
        const auto origins = m_treeDragOrigins;
        const bool moved = (mouse->position().toPoint() - m_dragStart).manhattanLength() >=
                           QApplication::startDragDistance();
        const bool structural = m_treeStructuralDrag;
        const auto raw = position - m_treePressScene;
        const auto delta = !structural && !mouse->modifiers().testFlag(Qt::ShiftModifier)
                               ? alignTreeDrag(raw, false)
                               : raw;
        // 先恢复只读预览，事务失败也保持原连接与位置。
        cancelTreeDrag();
        if (mouse->button() != Qt::LeftButton || !moved)
            return true;
        const auto center = m_view->mapToScene(m_view->viewport()->rect().center());
        const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
        if (structural)
        {
            if (auto *target = owner(m_view->itemAt(mouse->position().toPoint()));
                target && target->nodeId() != id)
                moveSelection(id, target->nodeId());
        }
        else
        {
            QMap<ID, QPointF> positions;
            for (const auto &child : branchIds(*sheet, id))
            {
                if (origins.contains(child))
                    positions[child] = origins.value(child) + delta;
                else if (sheet->nodes.value(child).manualPosition)
                    positions[child] = *sheet->nodes.value(child).manualPosition + delta;
            }
            const auto result = NodeCommands(m_commands, m_doc).setPositions(sheet->id, positions);
            if (const auto *error = std::get_if<AppError>(&result))
                statusBar()->showMessage(error->message, 8000);
        }
        m_view->centerOn(center);
        return true;
    }
    return false;
}
bool MainWindow::handleCanvasContextMenu(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::ContextMenu)
        return false;
    auto *gantt = qobject_cast<QGraphicsView *>(m_ganttPage);
    auto *view = watched == m_view->viewport() ? m_view : gantt;
    if (!view || watched != view->viewport())
        return false;
    auto *context = static_cast<QContextMenuEvent *>(event);
    const auto position = view->mapToScene(context->pos());
    auto *hit = view->itemAt(context->pos());
    ID edgeId, taskId;
    for (auto *item = hit; item; item = item->parentItem())
    {
        if (item->data(0x21C1).isValid())
            edgeId = item->data(0x21C1).toString();
        if (item->data(GanttView::kBarDataRole).isValid())
            taskId = item->data(GanttView::kBarDataRole).toString();
    }
    auto *selected = view == m_view ? owner(hit) : nullptr;
    const ID nodeId = selected ? selected->nodeId() : ID{};
    if (!nodeId.isEmpty())
    {
        const QScopedValueRollback<bool> preserve(m_keepCanvasView, true);
        if (!m_multiSelection.contains(nodeId))
            m_multiSelection.clear();
        selectNode(nodeId);
    }
    cancelTreeDrag();
    QMenu menu(this);
    menu.setObjectName("canvasContextMenu");
    menu.setToolTipsVisible(true);
    const auto report = [this](const auto &result)
    {
        if (const auto *error = std::get_if<AppError>(&result))
            statusBar()->showMessage(error->message, 8000);
    };
    if (!nodeId.isEmpty())
    {
        const auto *tree = activeTreeSheet();
        const bool several = m_multiSelection.size() > 1;
        if (!several)
        {
            menu.addAction(chromeIcon(Glyph::Branch),
                           tree ? QStringLiteral("添加子主题") : QStringLiteral("添加并连接新节点"),
                           [this, nodeId] { quickAddNode(nodeId); })
                ->setObjectName("quickAddNode");
            if (tree && nodeId != tree->rootId)
                menu.addAction(chromeIcon(Glyph::Sibling), QStringLiteral("添加同级主题"),
                               [this, nodeId]
                               { beginCanvasTitle(TitleEditKind::Sibling, nodeId); });
            menu.addAction(chromeIcon(Glyph::Edit), QStringLiteral("重命名 / 编辑"), this,
                           &MainWindow::renameSelectedNode);
            if (tree && m_foldAction->isEnabled())
                menu.addAction(m_foldAction);
            menu.addSeparator();
            menu.addAction(
                    chromeIcon(Glyph::Style), QStringLiteral("复制样式"),
                    [this]
                    {
                        if (const auto *node = selectedCanvasNode())
                        {
                            m_copiedNodeStyle = node->style;
                            statusBar()->showMessage(
                                QStringLiteral(
                                    "样式已复制，可粘贴到一个或多个主题。继承项跟随目标工作表。"),
                                5000);
                        }
                    })
                ->setObjectName("copyTopicStyle");
        }
        const auto pasteStyle = menu.addAction(
            chromeIcon(Glyph::Paste),
            several ? QStringLiteral("粘贴样式到 %1 个节点").arg(m_multiSelection.size())
                    : QStringLiteral("粘贴样式"),
            [this, nodeId, report]
            {
                if (!m_copiedNodeStyle)
                    return;
                auto style = *m_copiedNodeStyle;
                if (activeFlowSheet() && style.shape && !NodeShapes::isFlowBorder(*style.shape))
                    style.shape.reset();
                QMap<ID, NodeStyleOverride> targets{{nodeId, style}};
                for (const auto &id : m_multiSelection)
                    targets.insert(id, style);
                report(NodeCommands(m_commands, m_doc)
                           .setStyles(m_doc->project().activeSheetId, targets));
            });
        pasteStyle->setObjectName("pasteTopicStyle");
        pasteStyle->setEnabled(m_copiedNodeStyle.has_value());
        if (several)
            menu.addAction(chromeIcon(Glyph::Style), QStringLiteral("批量调整样式"),
                           [this]
                           {
                               auto *dock = findChild<QDockWidget *>("propertyDock");
                               auto *tabs = findChild<QTabWidget *>("propertyTabs");
                               if (dock && tabs)
                               {
                                   dock->show();
                                   dock->raise();
                                   tabs->setCurrentIndex(0);
                               }
                           })
                ->setObjectName("adjustSelectionStyle");
        if (tree)
        {
            const ID sheetId = tree->id;
            auto *structure =
                several ? &menu
                        : menu.addMenu(chromeIcon(Glyph::Relation), QStringLiteral("分支与连接"));
            if (!several)
            {
                if (tree->kind == "mindmap")
                    structure
                        ->addAction(QStringLiteral("整理此分支"),
                                    [this, sheetId, nodeId, report]
                                    {
                                        report(NodeCommands(m_commands, m_doc)
                                                   .resetPositions(sheetId, nodeId));
                                    })
                        ->setObjectName("organizeBranch");
                if (auto *focus = findChild<QAction *>("focusBranch"))
                    structure->addAction(focus);
                structure
                    ->addAction(QStringLiteral("从此主题创建关系线"),
                                [this, nodeId]
                                {
                                    m_pendingRelation = nodeId;
                                    statusBar()->showMessage(
                                        QStringLiteral("请点击目标主题；Esc或点击空白取消"));
                                })
                    ->setObjectName("quickRelation");
            }
            const auto annotate = [this, nodeId, sheetId, report](const QString &kind)
            {
                const auto *tree = activeTreeSheet();
                if (!tree || !tree->nodes.value(nodeId).parentId)
                {
                    statusBar()->showMessage(
                        QStringLiteral("请按Ctrl点选至少两个同父且连续的子主题"), 8000);
                    return;
                }
                auto selected = m_multiSelection;
                selected.insert(nodeId);
                QStringList ids;
                for (const auto &id : selected)
                    ids.append(id);
                report(
                    NodeCommands(m_commands, m_doc)
                        .createAnnotation(sheetId, *tree->nodes.value(nodeId).parentId, kind, ids,
                                          kind == "summary" ? QStringLiteral("概要") : QString()));
            };
            structure
                ->addAction(QStringLiteral("为所选主题添加外框"),
                            [annotate] { annotate("boundary"); })
                ->setObjectName("quickBoundary");
            structure
                ->addAction(QStringLiteral("为所选主题添加概要"),
                            [annotate] { annotate("summary"); })
                ->setObjectName("quickSummary");
        }
        if (!several)
        {
            auto *content = menu.addMenu(chromeIcon(Glyph::Note), QStringLiteral("节点内容"));
            if (tree)
            {
                content->addAction(m_propertiesAction);
                content->addAction(m_tagsAction);
                content->addAction(QStringLiteral("添加批注"), this, &MainWindow::editComments);
            }
            else if (auto *properties = findChild<QAction *>("editFlowNode"))
                content->addAction(properties);
            content
                ->addAction(QStringLiteral("插入 / 更换节点图片"),
                            [this, nodeId] { chooseNodeImage(nodeId); })
                ->setObjectName("insertNodeImage");
            if (const auto *node = selectedCanvasNode(); node && !node->imagePng.isEmpty())
                content->addAction(
                    QStringLiteral("移除节点图片"),
                    [this, nodeId, report]
                    {
                        report(ImageCommands(m_commands, m_doc)
                                   .setNodeImage(m_doc->project().activeSheetId, nodeId, {}));
                    });
            if (tree)
            {
                auto *clipboard = menu.addMenu(chromeIcon(Glyph::Copy), QStringLiteral("剪贴板"));
                for (const auto name : {"copyTopic", "cutTopic", "pasteTopic", "pasteOutline"})
                    if (auto *action = findChild<QAction *>(name))
                        clipboard->addAction(action);
                auto *study = menu.addMenu(chromeIcon(Glyph::Review), QStringLiteral("学习与任务"));
                for (const auto name : {"linkSelectedTask", "addReviewCard"})
                    if (auto *action = findChild<QAction *>(name))
                        study->addAction(action);
                addBranchLearningActions(*study, nodeId);
            }
        }
    }
    else if (!edgeId.isEmpty() && activeFlowSheet())
        menu.addAction(QStringLiteral("编辑连线"), [this, edgeId] { editFlowEdge(edgeId); });
    else if (view != m_view)
    {
        if (!taskId.isEmpty())
            menu.addAction(QStringLiteral("编辑任务"), [this, taskId] { editTask(taskId); });
        menu.addAction(QStringLiteral("新建任务"),
                       [this, report]
                       {
                           const auto result =
                               TaskCommands(m_commands, m_doc).addTask(QStringLiteral("新任务"));
                           report(result);
                           if (const auto *id = std::get_if<ID>(&result))
                               selectTask(*id);
                       });
    }
    else if (const auto *tree = activeTreeSheet())
    {
        const ID parent = tree->nodes.contains(m_selectedNodeId) ? m_selectedNodeId : tree->rootId;
        const bool automatic = tree->kind == QStringLiteral("fishbone");
        const std::optional<QPointF> placed =
            automatic ? std::nullopt : std::optional<QPointF>(position);
        menu.addAction(automatic ? QStringLiteral("新建子主题（自动排布）")
                                 : QStringLiteral("在此新建子主题"),
                       [this, parent, placed]
                       { beginCanvasTitle(TitleEditKind::Child, parent, placed); })
            ->setObjectName("createTopicHere");
        menu.addAction(QStringLiteral("恢复自动布局"), this, &MainWindow::resetTreeLayout)
            ->setObjectName("resetTreePositions");
    }
    else if (const auto *flow = activeFlowSheet())
    {
        const ID sheetId = flow->id;
        const QStringList roles{"process", "decision", "start", "end", "io"};
        const QStringList labels{QStringLiteral("处理节点"), QStringLiteral("判断节点"),
                                 QStringLiteral("起点"), QStringLiteral("终点"),
                                 QStringLiteral("输入/输出")};
        for (int i = 0; i < roles.size(); ++i)
            menu.addAction(
                    QStringLiteral("新建%1").arg(labels[i]),
                    [this, sheetId, position, role = roles[i], title = labels[i], report]
                    {
                        const auto result =
                            FlowCommands(m_commands, m_doc).addNode(sheetId, role, title, position);
                        report(result);
                        if (const auto *id = std::get_if<ID>(&result))
                            selectNode(*id);
                    })
                ->setObjectName("createFlowHere_" + roles[i]);
        menu.addAction(QStringLiteral("自动布局"), this, &MainWindow::layoutFlow);
    }
    if (nodeId.isEmpty())
    {
        menu.addSeparator();
        menu.addAction(QStringLiteral("在此插入图片"),
                       [this, position] { insertCanvasImage(position); })
            ->setObjectName("insertCanvasImageHere");
    }
    menu.exec(context->globalPos());
    return true;
}
} // namespace lingya
