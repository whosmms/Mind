#include "AuthTestTransport.h"
#include "commands/ImageCommands.h"
#include "graphics/CanvasImageItem.h"
#include "services/ImageService.h"
#include "services/OnlineAuthService.h"
#include "services/SyncService.h"
#include "services/TemplateLibrary.h"
#include <QBuffer>
#include <QContextMenuEvent>
#include <QPainter>
#include <QPainterPathStroker>
#include <QTextBrowser>
#include <QWheelEvent>
#include <QtTest>

// 崩溃链路用例用 _exit 绕过析构（模拟进程被杀）：POSIX 下由 unistd.h 声明，
// Windows 走 <process.h>。此前靠外部 -include unistd.h 才编得过 Linux 沙箱，属可移植性缺口。
#if defined(Q_OS_WIN)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "ai/AiService.h"
#include "ai/FakeAiProvider.h"
#include "ai/IAiProvider.h"
#include "ai/SecretStore.h"
#include "charts/GanttView.h"
#include "charts/TaskTableModel.h"
#include "commands/AiCommands.h"
#include "commands/CommandService.h"
#include "commands/FlowCommands.h"
#include "commands/NodeCommands.h"
#include "commands/PresentationCommands.h"
#include "commands/ReviewCommands.h"
#include "commands/SheetCommands.h"
#include "commands/TaskCommands.h"
#include "document/ProjectDocument.h"
#include "domain/Limits.h"
#include "domain/ProjectFactory.h"
#include "domain/ProjectValidator.h"
#include "features/PresentationController.h"
#include "features/ReviewService.h"
#include "graphics/NodeItem.h"
#include "services/AppearanceService.h"
#include "services/MindMapImport.h"
#include "services/ProjectJson.h"
#include "ui/AiPanel.h"
#include "ui/HomePage.h"
#include "ui/TemplateGallery.h"
#include "ui/IssuePanel.h"
#include "ui/ReviewPage.h"
#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QDirIterator>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QImage>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleOptionSpinBox>
#include <QStyleOptionViewItem>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

#include "app/MainWindow.h"
#include "app/RecoveryDialog.h"
#include "app/UserFilesDialog.h"
#include "app/LoginDialog.h"
#include "domain/Domain.h"
#include "domain/ProjectFactory.h"
#include "services/FileService.h"
#include "services/RecoveryService.h"
#include "services/SessionService.h"
#include "services/SettingsService.h"
#include "services/UserFileService.h"

using namespace lingya;

// 测试拦截系统URL派发，不启动浏览器或发出网络请求。
class LinkReceiver : public QObject
{
    Q_OBJECT
public:
    QUrl last;
    int count = 0;
public slots:
    void open(const QUrl &url) { last = url; ++count; }
};

// UI层测试（规范§3 tst_ui规划、§19.1）：进程内验证快捷键绑定与文件打开行为。
// QTest::keyClick走Qt事件系统（ShortcutMap），不经Windows输入队列，
// 因此不受真实环境IME与前台焦点干扰，可直接判定快捷键绑定正确性。
class UiDraftProvider : public IAiProvider
{
  public:
    explicit UiDraftProvider(ID nodeId) : IAiProvider(nullptr), m_nodeId(std::move(nodeId)) {}
    QJsonObject lastBody;
    void start(const QString &id, const QJsonObject &body) override
    {
        lastBody = body;
        const int generation = ++m_generation;
        const QJsonObject section{{"heading", QStringLiteral("来源摘要")},
                                  {"text", QStringLiteral("基于主题的原始正文")},
                                  {"sourceNodeIds", QJsonArray{m_nodeId}},
                                  {"origin", "source"}};
        const QJsonObject proposal{{"title", QStringLiteral("受控测试稿")},
                                   {"sections", QJsonArray{section}},
                                   {"warnings", QJsonArray{}}};
        const QJsonObject message{
            {"content", QString::fromUtf8(QJsonDocument(proposal).toJson(QJsonDocument::Compact))}};
        const QJsonObject response{{"model", "test-only"},
                                   {"choices", QJsonArray{QJsonObject{{"message", message}}}}};
        QTimer::singleShot(5, this,
                           [this, generation, id, response]
                           {
                               if (generation == m_generation)
                                   emit completed(id, response);
                           });
    }
    void cancel(const QString &) override
    {
        ++m_generation;
    }

  private:
    ID m_nodeId;
    int m_generation = 0;
};

class TstUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void canvasKeyboardAndGestures();
    void inlineNotesAutosaveKeepsInvalidDraft();
    void freeTreeMouseAndPlus();
    void canvasPlusKeepsNewNode_data();
    void canvasPlusKeepsNewNode();
    void flowAutoRoutes_data();
    void flowAutoRoutes();
    void flowCurveFollowsDraggedNode();
    void flowAutoRouteAndReconnect();
    void flowInlinePropertiesEditAndRoundTrip();
    void flowPropertyActionsAndEdgeSelection();
    void propertyTabsFollowNodeAndTaskSelection();
    void namedBorderShapesPersistAcrossDiagrams_data();
    void namedBorderShapesPersistAcrossDiagrams();
    void namedColorsAndCustomPicker();
    void instantStyleWheelAndBrand();
    void embeddedImagesAcrossViews_data();
    void embeddedImagesAcrossViews();
    void templateGalleryAndAiTutorial();
    void quickMouseRelationsGroupsAndImagePicker();
    void outlinePastePreviewsAndCommitsOnce();
    void dropAndPasteImages_data();
    void dropAndPasteImages();
    void focusBranchKeepsViewAndFolding();
    void dueReviewStartsOnlyAvailableCards();
    void historyCopyNeverOverwritesExistingFiles();
    void branchReviewLimitsQueueAndTopicPicker();
    void compareReviewSourceKeepsProgressAndFindsTopic();
    void branchDraftPreviewAndCardsFromSources();
    void draftSourceComparisonPreservesManualText();
    void legacyDraftComparisonLeavesUnverifiedHistoryUnknown();
    void topRightAccountShowsPreview_data();
    void topRightAccountShowsPreview();
    void onlineIdentityKeepsLocalDocumentAndHistory();
    void cloudRefreshKeepsExactSelection();
    void cloudWorkspaceSavesAndExports();
    void cloudDownloadOpensWithoutLocalFile();
    void inlineStyleKeepsUneditedValues_data();
    void inlineStyleKeepsUneditedValues();
    void inlineMetadataAndDraftIsolation();
    void homeNavigationKeepsEditorState();
    void homeTemplates_data();
    void homeTemplates();
    void homeRecentsAndCancelProtectContent();
    void homeRecentSearchAndDuplicateNames();
    void recentThumbnailsAndScenarioTemplates();
    void layoutCardsShowEditableStructures();
    void homeRecentSearchKeepsUnsavedProject();
    void commandSearchFiltersAndExecutes();
    void commandSearchHonorsContextAndDismissal();
    void commandSearchPreservesExistingShortcut();
    void topCommandBarStaysInSingleRow_data();
    void topCommandBarStaysInSingleRow();
    void homeRecoveryReturnsToEditor();
    void presentationPlaybackRestoresEditor();
    void exportDialogIsReadOnly();
    void exportCanvasWritesWithoutSelectionState();
    void sproutOpensAiByClickAndKeyboard();
    void sproutMovesAcrossMainWindow();
    void sproutResizesAndRemembersSize();
    void sproutVisibilityPreference();
    void sproutPositionAndSizeMenuOnHome();
    void sproutArrowKeysMoveWithinWindow();
    void sproutPausedMotionSurvivesReopen();
    void sproutTransparentAreaPassesClicks_data();
    void sproutTransparentAreaPassesClicks();
    void aiMapApplyOnceAndUndo();
    void aiStaleProposalKeepsCurrentContent();
    void aiRejectedDraftKeepsPriorPreviewRevision();
    void aiDraftEditApplyAndManage();
    void preferencesKeepDocumentAndDefaultShortcuts();
    void searchLocatesAcrossSheetsWithoutContentHistory();
    void desktopChromeKeepsCommandsAndViewState();
    void desktopChromeModesAndResponsiveLayout();
    void visualControlsStayInsideBounds_data();
    void visualControlsStayInsideBounds();
    void undoRedoViaShortcuts();
    void editorSheetManagementAndDeletion();
    void editorSheetDeletionProtectsUserData_data();
    void editorSheetDeletionProtectsUserData();
    void editorClipboardCopyAndCut();
    void cutTokenSurvivesSheetRoundTrip();
    void editorCrossSheetCutPreservesReferences_data();
    void editorCrossSheetCutPreservesReferences();
    void editorCrossSheetCutImpactKeepsToken_data();
    void editorCrossSheetCutImpactKeepsToken();
    void flowNodesShapesAndNoOp();
    void flowEdgesEditCycleAndRoundTrip();
    void flowDragAndLayoutAreSingleTransactions();
    void flowPortsCreateEdgeAndCancel();
    void offlineTasksMilestoneAndSelection();
    void ganttSheetFilterKeepsProjectAndHistory();
    void ganttClickKeepsPageDuringDrag();
    void offlineReviewGradesAndSourceChanges();
    void offlineReviewPicksTopics_data();
    void offlineReviewPicksTopics();
    void offlineCheckLocatesAndRefreshes();
    void editorClipboardRejectsStaleAndInvalid();
    void editorCanvasDragKeepsIdsAndRepairsFrames();
    void editorGlobalStylePrecedenceAndRoundTrip();
    void editorRelationsAndCommentsRoundTrip();
    void editorAnnotationsFollowStructure();
    void editorAnnotationEditDeleteAndThemeColor();
    void editorFilterRestoresExpansionAndKeepsNewChild();
    void editorGanttDatesUseCommand();
    void redoWithEditorFocus_data();
    void redoWithEditorFocus();
    void saveAsDialogRoundTripAndCancel();
    void foldedXMindCanBeExpandedFromCanvas();
    void flowBoxSelectsNodes();
    void importExternalMapRoundTrip_data();
    void importExternalMapRoundTrip();
    void svgExportFromEditor();
    void searchReplaceEditorWorkflow();
    void presentationScreenSeparation();
    void undoRedoDisabledBeforeAnyEdit();
    void openFileRestoresContent();
    void openFileFailureKeepsProject();
    void recentFilesMenuOpensEntry();
    void recentFilesMissingEntryRemoved();
    void ganttHostSwitchAndAttach();
    void recentFilesCancelKeepsUnsavedContentAndEntry();
    void outlineEditingRoundTrip();
    void outlineCancelAndUndoSelection();
    void rootRenameUsesSharedRulesAndTaskLinkage();
    void nodeMetadataSurvivesEditorAndFileRoundTrip();
    void nodeMetadataNoOpKeepsWindowClean();
    void nodePropertiesEditClearUndoAndRoundTrip();
    void nodePropertiesCancelInvalidAndUnknownIcon();
    void nodeIconResourcesAndMeasurement();
    void nodeStyleShapes_data();
    void nodeStyleShapes();
    void nodeStyleEditUndoAndRoundTrip();
    void nodeStyleCancelInvalidResetAndNoOp();
    void nodeStyleUneditedFontOverride_data();
    void nodeStyleUneditedFontOverride();
    void nodeStyleMixedHundredNodes();
    void nodeTagsEditUndoAndRoundTrip();
    void nodeTagsNoOpCancelAndInputMethod();
    void nodeTagsLimits_data();
    void nodeTagsLimits();
    void outlineTagFilterIsTemporary();
    void outlineTagFilterTracksUndoAndRemoval();
    void ganttLazyLoadRefreshAndUndo();
    void previewZoomAndLongTitle();
    void treeCanvasNodesEdgesSelectionAndRename();
    void treeCanvasHundredNodesRoundTrip();
    void thousandNodeCanvasReusesGraphics();
    void fishboneCanvasUsesFishboneLayout();
    void fishboneCanvasDeepWideNoOverlap();
    void treeCanvasCollapsedSelectionIsViewOnly();
    void multilineTitleInputMethodAndCancel();
    void siblingKeyboardInsertionRoundTrip();
    void deletionCancelAndRootProtection();
    void deletionPoliciesAndUndo_data();
    void deletionPoliciesAndUndo();
    void exportManualFixtures();
    void unsavedPromptButtonsAreChineseAndCancelKeepsContent();
    // 恢复快照（规范§11.3、原设计§8）——放最后：前序测试在隔离空恢复根目录下不受影响
    void recoverySnapshotWrittenOnlyForDirtyChangedContent();
    void recoveryAdoptionGoesThroughCommandTransaction();
    void recoveryOfferDialogAdoptAndIgnoreAll();
    void recoveryAdoptionFromOpenedFileRefreshesTitle();
    void recoveryAdoptionSurvivesRestartAndFailedSave();
    void recoveryOpeningAnotherProjectClearsSnapshotStatus();
    void recoveryProcessCrashEndToEnd();
    // 登录会话（D-M2-02）——放最后：前序测试在未登录现状下不受影响
    void loggedInSaveNamesIntoOwnedFolderOnly();
    void loggedInOpenRejectsOthersButAllowsPublicAndOwn();
    void loginSessionRejectsWrongPassword();
    void loggedOutOpensAnyFileUnchanged();
    void loggedInOpensFileLooseInUsersRoot();
    void ownedOpenCancelKeepsUnsavedProject();
    void ownedSaveProtectsExternalChanges_data();
    void ownedSaveProtectsExternalChanges();
    void ownedListUsesStableFileIdentity_data();
    void ownedListUsesStableFileIdentity();
    void loginDialogValidationRegistrationAndCancel();
    void ownedListPreservesRepeatedExtension();
    void ownedSaveRejectsEmptyNameForDotFile();

private:
  static void loadEditorFixture(MainWindow &window, Project project)
  {
      QTimer::singleShot(5000, &window,
                         []
                         {
                             if (auto *dialog =
                                     qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                             {
                                 qWarning() << "未应答窗口" << dialog->windowTitle();
                                 if (auto *box = qobject_cast<QMessageBox *>(dialog))
                                     qWarning() << box->text();
                                 QTest::qFail("新增交互留下了未应答的模态窗口", __FILE__, __LINE__);
                                 dialog->reject();
                             }
                         });
      auto *doc = window.findChild<ProjectDocument *>();
      doc->replaceProject(std::move(project));
      window.findChild<CommandService *>()->clearHistory();
      doc->setClean();
      doc->notifyChanged();
  }
  static void chooseTopic(MainWindow &window, const ID &id)
  {
      auto *outline = window.findChild<QTreeWidget *>("topicOutline");
      for (QTreeWidgetItemIterator it(outline); *it; ++it)
          if ((*it)->data(0, Qt::UserRole).toString() == id)
          {
              outline->setCurrentItem(*it);
              return;
          }
      QTest::qFail("找不到大纲主题", __FILE__, __LINE__);
  }
  static void runEditor(MainWindow &window, const char *action, const char *name,
                        std::function<void(QDialog *)> answer)
  {
      QTimer::singleShot(0, &window,
                         [&window, name, answer]
                         {
                             auto *dialog = window.findChild<QDialog *>(QString::fromLatin1(name));
                             if (!dialog || !dialog->isVisible())
                             {
                                 QTest::qFail("新增窗口未显示", __FILE__, __LINE__);
                                 return;
                             }
                             answer(dialog);
                             if (dialog->isVisible())
                                 dialog->reject();
                         });
      window.findChild<QAction *>(QString::fromLatin1(action))->trigger();
  }
  static void chooseStyleColor(QWidget *widget, const char *name, const QString &color)
  {
      auto *box = widget->findChild<QComboBox *>(name);
      QVERIFY(box);
      const int index = box->findData(color);
      QVERIFY(index >= 0);
      box->setCurrentIndex(index);
  }
  static void answerNodeTags(MainWindow &window, std::function<void(QDialog *)> answer)
  {
      QTimer::singleShot(0, &window,
                         [&window, answer]
                         {
                             auto *dialog =
                                 window.findChild<QDialog *>(QStringLiteral("nodeTagsDialog"));
                             if (!dialog || !dialog->isVisible())
                             {
                                 QTest::qFail("未显示标签窗口", __FILE__, __LINE__);
                                 return;
                             }
                             answer(dialog);
                             if (dialog->isVisible())
                                 dialog->reject();
                         });
  }
  static void addDraftTag(QDialog *dialog, const QString &value)
  {
      QTimer::singleShot(0, dialog,
                         [dialog, value]
                         {
                             auto *input = dialog->findChild<QInputDialog *>();
                             if (!input)
                             {
                                 QTest::qFail("未显示新增标签输入框", __FILE__, __LINE__);
                                 return;
                             }
                             input->setTextValue(value);
                             input->accept();
                         });
      dialog->findChild<QPushButton *>(QStringLiteral("addNodeTag"))->click();
  }
  static void answerNodeStyle(MainWindow &window, std::function<void(QDialog *)> answer)
  {
      QTimer::singleShot(0, &window,
                         [&window, answer]
                         {
                             auto *dialog =
                                 window.findChild<QDialog *>(QStringLiteral("nodeStyleDialog"));
                             if (dialog == nullptr || !dialog->isVisible())
                             {
                                 QTest::qFail("未显示节点样式对话框", __FILE__, __LINE__);
                                 return;
                             }
                             answer(dialog);
                             if (dialog->isVisible())
                                 dialog->reject();
                         });
  }

    static void answerNodeProperties(MainWindow &window, std::function<void(QDialog *)> answer)
    {
        QTimer::singleShot(0, &window, [&window, answer]
        {
            auto *dialog = window.findChild<QDialog *>(QStringLiteral("nodePropertiesDialog"));
            if (dialog == nullptr || !dialog->isVisible())
            {
                QTest::qFail("未显示主题属性对话框", __FILE__, __LINE__);
                return;
            }
            answer(dialog);
            // 测试断言失败或预检拒绝时仍关闭模态窗口，避免测试挂起。
            if (dialog->isVisible())
                dialog->reject();
        });
    }

    QTemporaryDir m_settingsDir;   // QSettings重定向目录（initTestCase设置，成员保活）
    QTemporaryDir m_recoveryDir;   // 恢复快照重定向目录（initTestCase设置，成员保活）
    QTemporaryDir m_sessionDir;    // 会话根重定向目录（D-M2-02登录功能隔离）

    static QMap<ID, NodeItem *> canvasNodes(QGraphicsView *view)
    {
        QMap<ID, NodeItem *> result;
        for (QGraphicsItem *item : view->scene()->items())
            if (auto *node = dynamic_cast<NodeItem *>(item))
                result.insert(node->nodeId(), node);
        return result;
    }

    static Project canvasProject(int groups = 2, int children = 2)
    {
        Project project = ProjectFactory::createMindmap(QStringLiteral("整树画布验证"));
        auto &sheet = std::get<TreeSheet>(project.sheets.first());
        sheet.nodes[sheet.rootId].title = QStringLiteral("课程项目");
        for (int group = 0; group < groups; ++group)
        {
            TreeNode branch;
            branch.id = canvasId(QStringLiteral("branch-%1").arg(group));
            branch.title = QStringLiteral("阶段%1").arg(group + 1);
            branch.parentId = sheet.rootId;
            branch.order = group;
            sheet.nodes.insert(branch.id, branch);
            for (int child = 0; child < children; ++child)
            {
                TreeNode node;
                node.id = canvasId(QStringLiteral("leaf-%1-%2").arg(group).arg(child));
                node.title = QStringLiteral("任务%1-%2").arg(group + 1).arg(child + 1);
                node.parentId = branch.id;
                node.order = child;
                sheet.nodes.insert(node.id, node);
            }
        }
        return project;
    }

    // R11鱼骨样例：工厂建好“问题+6类原因”，再按需给每类挂原因链。
    static Project fishboneProject(int reasonsPerCategory, int depth, bool collapseThird)
    {
        Project project = ProjectFactory::createFishbone(QStringLiteral("鱼骨画布验证"));
        auto &sheet = std::get<TreeSheet>(project.sheets.first());
        QVector<QPair<int, ID>> categories;
        for (auto it = sheet.nodes.constBegin(); it != sheet.nodes.constEnd(); ++it)
            if (it.value().parentId == sheet.rootId)
                categories.append({it.value().order, it.key()});
        std::sort(categories.begin(), categories.end());
        for (int c = 0; c < categories.size(); ++c)
        {
            for (int r = 0; r < reasonsPerCategory; ++r)
            {
                ID parent = categories.at(c).second;
                for (int d = 0; d < (r == 0 ? depth : 1); ++d)
                {
                    TreeNode node;
                    node.id = canvasId(QStringLiteral("fish-%1-%2-%3").arg(c).arg(r).arg(d));
                    node.title =
                        (c + r + d) % 3 == 0
                            ? QStringLiteral("原因%1-%2-%3较长的中文说明文字").arg(c).arg(r).arg(d)
                            : QStringLiteral("原因%1-%2-%3").arg(c).arg(r).arg(d);
                    node.parentId = parent;
                    node.order = d == 0 ? r : 0;
                    sheet.nodes.insert(node.id, node);
                    parent = node.id;
                }
            }
        }
        if (collapseThird && categories.size() > 2)
            sheet.nodes[categories.at(2).second].collapsed = true;
        return project;
    }

    // 鱼骨几何检查：节点框互不相交；每条连线除首尾所在节点外不穿过其他节点框。
    static void verifyFishboneGeometry(QGraphicsView *view, int expectedEdges)
    {
        const auto nodes = canvasNodes(view);
        const auto values = nodes.values();
        for (int i = 0; i < values.size(); ++i)
            for (int j = i + 1; j < values.size(); ++j)
                QVERIFY2(!values.at(i)->sceneBoundingRect().intersects(
                             values.at(j)->sceneBoundingRect()),
                         qPrintable(values.at(i)->toolTip() + QStringLiteral(" 与 ") +
                                    values.at(j)->toolTip() + QStringLiteral(" 重叠")));
        int edges = 0;
        for (QGraphicsItem *item : view->scene()->items())
        {
            auto *edge = dynamic_cast<QGraphicsPathItem *>(item);
            if (edge == nullptr || item->data(NodeItem::kFoldRole).isValid())
                continue;
            ++edges;
            QVERIFY(edge->zValue() < 0);
            QVERIFY(edge->acceptedMouseButtons() == Qt::NoButton);
            const QPainterPath path = edge->path();
            QVERIFY(path.elementCount() >= 2);
            const QPointF first = path.elementAt(0);
            const QPointF last = path.elementAt(path.elementCount() - 1);
            for (NodeItem *node : values)
            {
                const QRectF rect = node->sceneBoundingRect();
                if (rect.contains(first) || rect.contains(last))
                    continue;
                for (int step = 0; step <= 200; ++step)
                    QVERIFY2(!rect.contains(path.pointAtPercent(step / 200.0)),
                             qPrintable(QStringLiteral("连线穿过 ") + node->toolTip()));
            }
        }
        QCOMPARE(edges, expectedEdges);
    }

    static ID canvasId(const QString &name)
    {
        // 测试标签映射为稳定UUID，满足工程文件严格读入规则。
        const QUuid space(QStringLiteral("6ba7b810-9dad-11d1-80b4-00c04fd430c8"));
        return QUuid::createUuidV5(space, name.toUtf8()).toString(QUuid::WithoutBraces);
    }

    static Project deletionProject()
    {
        Project project = canvasProject(3, 1);
        auto &sheet = std::get<TreeSheet>(project.sheets.first());
        const ID branch = canvasId(QStringLiteral("branch-1"));
        const ID leaf = canvasId(QStringLiteral("leaf-1-0"));
        Task linked;
        linked.id = canvasId(QStringLiteral("linked-task"));
        linked.title = sheet.nodes.value(branch).title;
        linked.source = TaskSource{sheet.id, branch};
        linked.startDate = QDate(2026, 10, 25);
        linked.endDate = QDate(2026, 10, 28);
        project.tasks.append(linked);
        Task dependent;
        dependent.id = canvasId(QStringLiteral("dependent-task"));
        dependent.title = QStringLiteral("后续独立任务");
        dependent.predecessorIds.append(linked.id);
        project.tasks.append(dependent);
        Relation relation;
        relation.id = canvasId(QStringLiteral("relation"));
        relation.sourceId = leaf;
        relation.targetId = canvasId(QStringLiteral("branch-2"));
        relation.style = sheet.defaultEdgeStyle;
        sheet.relations.append(relation);
        GroupAnnotation annotation;
        annotation.id = canvasId(QStringLiteral("annotation"));
        annotation.parentId = sheet.rootId;
        annotation.kind = QStringLiteral("boundary");
        annotation.memberIds = {branch, canvasId(QStringLiteral("branch-2"))};
        annotation.text = QStringLiteral("删除影响验证");
        annotation.color = QStringLiteral("#247A62");
        sheet.annotations.append(annotation);
        Comment comment;
        comment.id = canvasId(QStringLiteral("comment"));
        comment.nodeId = leaf;
        comment.author = QStringLiteral("验收样例");
        comment.body = QStringLiteral("删除时一起清理此批注");
        comment.createdAt = comment.updatedAt = QDateTime::currentDateTimeUtc();
        sheet.comments.append(comment);
        const auto card = ReviewService::createCard(project, sheet.id, branch);
        if (card.has_value())
            project.cards.append(*card);
        PresentationRoute route;
        route.id = canvasId(QStringLiteral("route"));
        route.sheetId = sheet.id;
        route.title = QStringLiteral("保留的讲解路线");
        route.steps.append(
            {canvasId(QStringLiteral("step")), leaf, QStringLiteral("来源可能被删除")});
        project.routes.append(route);
        TextDraft draft;
        draft.id = canvasId(QStringLiteral("draft"));
        draft.sourceSheetId = sheet.id;
        draft.title = QStringLiteral("保留的文稿");
        draft.sourceRevision = project.revision;
        draft.createdAt = QDateTime::currentDateTimeUtc();
        draft.sections.append(
            {QStringLiteral("内容"), QStringLiteral("保持原文"), {leaf}, QStringLiteral("source")});
        project.drafts.append(draft);
        return project;
    }

    static void answerDeletion(const QString &button, QString *message = nullptr)
    {
        QTimer::singleShot(0,
                           [button, message]
                           {
                               for (QWidget *top : QApplication::topLevelWidgets())
                               {
                                   if (auto *box = qobject_cast<QMessageBox *>(top))
                                   {
                                       if (message != nullptr)
                                           *message = box->text();
                                       const QString capture =
                                           qEnvironmentVariable("LINGYA_DELETE_CAPTURE");
                                       if (!capture.isEmpty())
                                           box->grab().save(capture);
                                       if (auto *choice = findButton(*box, button))
                                           choice->click();
                                       else
                                           box->reject();
                                   }
                               }
                           });
    }

    static void answerCanvasTitle(MainWindow &window, const QString &title, bool accept = true)
    {
        const auto editors =
            window.findChildren<QPlainTextEdit *>(QStringLiteral("canvasTitleEditor"));
        QVERIFY(!editors.isEmpty());
        auto *editor = editors.last();
        editor->setPlainText(title);
        QTest::keyClick(editor, accept ? Qt::Key_Return : Qt::Key_Escape);
    }

    static void answerTitleDialog(const QString &title, bool accept = true)
    {
        // 鼠标事件可能先处理定时器再打开对话框，等待可见实例后再应答。
        auto *timer = new QTimer(qApp);
        timer->setInterval(1);
        connect(timer, &QTimer::timeout, timer,
                [timer, title, accept]
                {
                    for (QWidget *widget : QApplication::topLevelWidgets())
                    {
                        if (auto *dialog = qobject_cast<QInputDialog *>(widget);
                            dialog != nullptr && dialog->isVisible())
                        {
                            timer->stop();
                            dialog->setTextValue(title);
                            if (accept)
                                dialog->accept();
                            else
                                dialog->reject();
                            timer->deleteLater();
                            return;
                        }
                    }
                });
        timer->start();
        QTimer::singleShot(3000, timer, &QObject::deleteLater);
    }

    // 进程级崩溃E2E子进程阶段（initTestCase识别LINGYA_E2E_PHASE=1进入）：
    // 写快照后不带任何清理地硬退出，模拟真实崩溃；失败以退出码2报告
    void runCrashPhaseChildAndExit();

    static void autoCloseMessageBoxes() {
        // openFile失败路径会弹模态错误框，测试中定时自动关闭（close对QMessageBox等同取消）
        QTimer::singleShot(0, [] {
            for (QWidget* top : QApplication::topLevelWidgets())
                if (auto* box = qobject_cast<QMessageBox*>(top)) box->close();
        });
    }
    // 找到“最近文件”子菜单（标题含该文字即可，不依赖快捷键助记符细节）
    QMenu* findRecentMenu(const MainWindow& window) const {
        const auto menus = window.findChildren<QMenu*>();
        for (QMenu* menu : menus)
            if (menu->title().contains(QStringLiteral("最近文件"))) return menu;
        return nullptr;
    }
    // 当前顶层恢复预览对话框（offerRecoverySnapshots用open()显示，非阻塞）。
    // 只认可见实例：已finish但deleteLater尚未执行的旧对话框保持隐藏，不应误认
    static RecoveryDialog* findRecoveryDialog() {
        for (QWidget* top : QApplication::topLevelWidgets())
            if (auto* dialog = qobject_cast<RecoveryDialog*>(top); dialog != nullptr && dialog->isVisible())
                return dialog;
        return nullptr;
    }
    // 按文字前缀找按钮（如“采用(&A)”）
    static QAbstractButton* findButton(const QWidget& parent, const QString& prefix) {
        const auto buttons = parent.findChildren<QAbstractButton*>();
        for (QAbstractButton* button : buttons)
            if (button->text().startsWith(prefix)) return button;
        return nullptr;
    }
    // 生成一份快照内容：工厂工程+根主题改名（测试夹具直接构造值，非运行时行为）
    static Project makeRecoveredProject(const QString& projectTitle, const QString& rootTitle) {
        Project project = ProjectFactory::createMindmap(projectTitle);
        for (Sheet& sheet : project.sheets)
            if (auto* tree = std::get_if<TreeSheet>(&sheet)) {
                tree->nodes[tree->rootId].title = rootTitle;
                ++tree->nodes[tree->rootId].contentRevision;
            }
        return project;
    }
};

void TstUi::initTestCase() {
#ifdef Q_OS_WIN
    // 无屏幕平台不自动枚举Windows字体；显式加载仅影响测试进程。
    if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
    {
        const QString fontPath =
            QDir(qEnvironmentVariable("WINDIR")).filePath(QStringLiteral("Fonts/msyh.ttc"));
        if (QFile::exists(fontPath))
        {
            QFontDatabase::addApplicationFont(fontPath);
            QApplication::setFont(QFont(QStringLiteral("Microsoft YaHei"), 10));
        }
    }
#endif
    QFile theme(QStringLiteral(":/lingya/styles/light.qss"));
    QVERIFY(theme.open(QIODevice::ReadOnly | QIODevice::Text));
    qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
    // 测试隔离：QSettings重定向到临时目录（IniFormat），不读写真实用户设置
    QVERIFY(m_settingsDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    qApp->setOrganizationName(QStringLiteral("lingya-selftest"));
    qApp->setApplicationName(QStringLiteral("lingya-tst-ui"));
    // 恢复快照同样重定向到空临时目录：真实AppLocalData中的遗留快照不会弹预览对话框
    QVERIFY(m_recoveryDir.isValid());
    MainWindow::setRecoveryRootForTest(m_recoveryDir.path());
    QVERIFY(m_sessionDir.isValid());
    MainWindow::setSessionRootForTest(m_sessionDir.path());
    // 进程级崩溃E2E的子进程分支：完成快照写入后硬退出，不再执行任何测试槽
    if (qEnvironmentVariable("LINGYA_E2E_PHASE") == QStringLiteral("1"))
        runCrashPhaseChildAndExit();
}

void TstUi::runCrashPhaseChildAndExit() {
    const QString root = qEnvironmentVariable("LINGYA_E2E_ROOT");
    if (root.isEmpty()) _exit(2);
    MainWindow::setRecoveryRootForTest(root);
    MainWindow window;
    if (!window.renameRootTo(QStringLiteral("崩溃链路内容"))) _exit(2);
    // 30秒定时回调直接调用：脏文档且内容变化，应写一份快照
    if (!QMetaObject::invokeMethod(&window, "writeRecoverySnapshot")) _exit(2);
    const QVector<RecoveryService::SnapshotInfo> snapshots =
        RecoveryService::list(root, window.currentProjectId());
    if (snapshots.size() != 1) _exit(2);
    fprintf(stdout, "LINGYA_E2E_PROJECT=%s\n", qPrintable(window.currentProjectId()));
    fflush(stdout);
    // 模拟崩溃：不执行析构、不清理快照、不做任何保存，直接终止进程
    _exit(1);
}

void TstUi::undoRedoDisabledBeforeAnyEdit() {
    // 规范§5.1：未做任何编辑时撤销/重做栈为空；重启或打开新工程后历史清空
    MainWindow w;
    w.show();
    QVERIFY(QTest::qWaitForWindowActive(&w));   // WindowShortcut要求窗口处于active状态
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));

    // 无编辑历史时按Ctrl+Z/Ctrl+Y不应有任何效果
    QTest::keyClick(&w, Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(&w, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));
}

void TstUi::undoRedoViaShortcuts() {
    MainWindow w;
    w.show();
    QVERIFY(QTest::qWaitForWindowActive(&w));   // WindowShortcut要求窗口处于active状态
    QVERIFY(w.renameRootTo(QStringLiteral("第一次修改")));
    QCOMPARE(w.currentRootTitle(), QStringLiteral("第一次修改"));

    // 注意：QTest::keyClick(QWindow*,...)走窗口系统事件流（QShortcutMap），
    // 与真实键盘一致；QWidget重载会绕过快捷键匹配导致误报
    QWindow* win = w.windowHandle();
    QVERIFY(win != nullptr);

    // Ctrl+Z撤销：回“中心主题”
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));

    // Ctrl+Y重做
    QTest::keyClick(win, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("第一次修改"));

    // Ctrl+Z撤销后再用Ctrl+Shift+Z重做（统一规范§14.1的别名）
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("第一次修改"));

    // 连续多次编辑后逐步撤销到最初
    QVERIFY(w.renameRootTo(QStringLiteral("第二次修改")));
    QVERIFY(w.renameRootTo(QStringLiteral("第三次修改")));
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("第二次修改"));
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("第一次修改"));
    QTest::keyClick(win, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));
}

void TstUi::redoWithEditorFocus_data()
{
    QTest::addColumn<QString>("focusName");
    QTest::addColumn<bool>("shiftZ");
    QTest::newRow("大纲-CtrlY") << QStringLiteral("topicOutline") << false;
    QTest::newRow("大纲-CtrlShiftZ") << QStringLiteral("topicOutline") << true;
    QTest::newRow("画布-CtrlY") << QStringLiteral("topicPreview") << false;
    QTest::newRow("画布-CtrlShiftZ") << QStringLiteral("topicPreview") << true;
}

void TstUi::redoWithEditorFocus()
{
    QFETCH(QString, focusName);
    QFETCH(bool, shiftZ);
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    auto *focus = window.findChild<QWidget *>(focusName);
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QVERIFY(focus && document && commands && outline && view);
    const ID rootId = outline->currentItem()->data(0, Qt::UserRole).toString();
    const QString before = window.currentRootTitle();
    QVERIFY(window.renameRootTo(QStringLiteral("焦点内快捷键改名")));
    focus->setFocus();
    QTRY_VERIFY(focus->hasFocus());
    QSignalSpy changed(document, &ProjectDocument::changed);
    QTest::keyClick(window.windowHandle(), Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(window.currentRootTitle(), before);
    QVERIFY(commands->canRedo());
    QTRY_VERIFY(focus->hasFocus());
    QTest::keyClick(window.windowHandle(), shiftZ ? Qt::Key_Z : Qt::Key_Y,
                    shiftZ ? Qt::ControlModifier | Qt::ShiftModifier : Qt::ControlModifier);
    QCOMPARE(changed.count(), 2);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("焦点内快捷键改名"));
    QVERIFY(!commands->canRedo());
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), rootId);
    QCOMPARE(outline->currentItem()->text(0), window.currentRootTitle());
    QVERIFY(canvasNodes(view).contains(rootId));
    QCOMPARE(canvasNodes(view).value(rootId)->toolTip(), window.currentRootTitle());
}

void TstUi::saveAsDialogRoundTripAndCancel()
{
    // 自动化仅驱动Qt文件对话框，不据此声称覆盖Windows原生对话框/真实键盘。
    const bool previousNative = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restoreNative = qScopeGuard(
        [previousNative]
        { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previousNative); });
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString firstPath = dir.filePath(QStringLiteral("首次另存.lingya"));
    const QString secondPath = dir.filePath(QStringLiteral("改名后另存.lingya"));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    auto *saveAs = window.findChild<QAction *>("exportLocalProject");
    QVERIFY(saveAs);
    QVERIFY(window.renameRootTo(QStringLiteral("首次保存内容")));
    int answered = 0;
    bool accepted = false;
    QString destination = firstPath;
    bool cancel = false;
    QTimer responder;
    responder.setInterval(1);
    connect(&responder, &QTimer::timeout, &window,
            [&]
            {
                auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                if (dialog == nullptr || !dialog->isVisible())
                    return;
                responder.stop();
                ++answered;
                if (cancel)
                    dialog->reject();
                else
                {
                    dialog->selectFile(destination);
                    accepted = QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                    if (dialog->isVisible())
                        dialog->reject();
                }
            });
    responder.start();
    QTest::keyClick(window.windowHandle(), Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(answered, 1);
    QVERIFY(accepted);
    QVERIFY(!document->isModified());
    const auto first = FileService::load(firstPath);
    QVERIFY(std::holds_alternative<Project>(first));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(first)),
             ProjectJson::toJson(document->project()));

    QVERIFY(window.renameRootTo(QStringLiteral("取消另存后保留的修改")));
    const auto beforeCancel = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    const QString title = window.windowTitle();
    cancel = true;
    responder.start();
    saveAs->trigger();
    QCOMPARE(answered, 2);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), beforeCancel);
    QCOMPARE(window.windowTitle(), title);
    QVERIFY(document->isModified());

    cancel = false;
    destination = secondPath;
    responder.start();
    saveAs->trigger();
    QCOMPARE(answered, 3);
    QVERIFY(!document->isModified());
    QCOMPARE(window.windowTitle(), QStringLiteral("改名后另存 - 灵芽思维"));
    QVERIFY(window.renameRootTo(QStringLiteral("继续保存只更新新文件")));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    // 上一次导出不授权再次写盘。未登录按保存先进入登录，取消后原文件不变。
    bool loginOpened = false;
    QTimer loginResponder;
    connect(&loginResponder, &QTimer::timeout, &window,
            [&]
            {
                if (auto *dialog = window.findChild<QDialog *>("onlineAccountDialog"))
                {
                    loginResponder.stop();
                    loginOpened = true;
                    dialog->reject();
                }
            });
    loginResponder.start(5);
    QTest::keyClick(window.windowHandle(), Qt::Key_S, Qt::ControlModifier);
    QVERIFY(loginOpened);
    QVERIFY(document->isModified());
    const auto afterCancel = FileService::load(secondPath);
    QVERIFY(std::holds_alternative<Project>(afterCancel));
    QCOMPARE(std::get<Project>(afterCancel).id, document->project().id);
    QVERIFY(ProjectJson::toJson(std::get<Project>(afterCancel)) !=
            ProjectJson::toJson(document->project()));
    QVERIFY(window.exportProjectTo(secondPath));
    QCOMPARE(answered, 3);
    QVERIFY(!document->isModified());
    const auto firstAfter = FileService::load(firstPath);
    const auto second = FileService::load(secondPath);
    QVERIFY(std::holds_alternative<Project>(firstAfter));
    QVERIFY(std::holds_alternative<Project>(second));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(firstAfter)),
             ProjectJson::toJson(std::get<Project>(first)));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(second)),
             ProjectJson::toJson(document->project()));
    MainWindow reopened;
    QVERIFY(reopened.openFile(secondPath));
    QCOMPARE(reopened.currentRootTitle(), QStringLiteral("继续保存只更新新文件"));
}

void TstUi::openFileRestoresContent() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("ui保存.lingya"));

    MainWindow w1;
    QVERIFY(w1.renameRootTo(QStringLiteral("保存内容验证")));
    QVERIFY(w1.saveProjectTo(path));

    MainWindow w2;
    QVERIFY(w2.openFile(path));
    QCOMPARE(w2.currentRootTitle(), QStringLiteral("保存内容验证"));
    // 工程标题来自文件：M0无修改工程标题的入口，打开文件后标题栏显示文件基名（D-M0-12）
    QVERIFY(w2.windowTitle().contains(QStringLiteral("ui保存")));
}

void TstUi::openFileFailureKeepsProject() {
    MainWindow w;
    QVERIFY(w.renameRootTo(QStringLiteral("保留验证")));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("bad.lingya"));
    QFile bad(path);
    QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Text));
    bad.write("{ 这是坏JSON");
    bad.close();

    autoCloseMessageBoxes();
    QVERIFY(!w.openFile(path));   // 加载失败
    QCOMPARE(w.currentRootTitle(), QStringLiteral("保留验证"));   // 原工程保持不变（R04）
}

void TstUi::recentFilesMenuOpensEntry() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("最近验证.lingya"));

    MainWindow writer;
    QVERIFY(writer.renameRootTo(QStringLiteral("最近文件内容")));
    QVERIFY(writer.saveProjectTo(path));   // 另存成功即记录最近文件

    // 新窗口：另存后“最近文件”子菜单含该路径
    QMenu* recent = findRecentMenu(writer);
    QVERIFY(recent != nullptr);
    QVERIFY(!recent->actions().isEmpty());
    bool found = false;
    for (QAction* action : recent->actions())
        found = found || action->text() == QFileInfo(path).absoluteFilePath();
    QVERIFY(found);

    // 第二个窗口新建工程后，通过菜单项重新打开该文件
    MainWindow reader;
    QVERIFY(reader.renameRootTo(QStringLiteral("临时内容")));
    QVERIFY(reader.saveProjectTo(dir.filePath(QStringLiteral("另一工程.lingya"))));
    QMenu* readerRecent = findRecentMenu(reader);
    QVERIFY(readerRecent != nullptr);
    QAction* entry = nullptr;
    for (QAction* action : readerRecent->actions())
        if (action->text() == QFileInfo(path).absoluteFilePath()) entry = action;
    QVERIFY(entry != nullptr);

    entry->trigger();   // 无未保存修改时直接打开，不弹框
    QCOMPARE(reader.currentRootTitle(), QStringLiteral("最近文件内容"));
    QVERIFY(reader.windowTitle().contains(QStringLiteral("最近验证")));
}

void TstUi::recentFilesMissingEntryRemoved() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("会被删除.lingya"));

    MainWindow window;
    QVERIFY(window.renameRootTo(QStringLiteral("占位")));
    QVERIFY(window.saveProjectTo(path));
    QMenu* recent = findRecentMenu(window);
    QVERIFY(recent != nullptr);
    QVERIFY(QFile::remove(path));   // 文件在磁盘上被移除

    QAction* entry = nullptr;
    for (QAction* action : recent->actions())
        if (action->text() == QFileInfo(path).absoluteFilePath()) entry = action;
    QVERIFY(entry != nullptr);

    autoCloseMessageBoxes();
    entry->trigger();   // 文件缺失：提示后移除记录，原工程保持
    QCOMPARE(window.currentRootTitle(), QStringLiteral("占位"));

    bool stillListed = false;
    for (QAction* action : recent->actions())
        stillListed = stillListed || action->text() == QFileInfo(path).absoluteFilePath();
    QVERIFY(!stillListed);   // P01：文件缺失可移除记录
}

void TstUi::recentFilesCancelKeepsUnsavedContentAndEntry()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("取消打开验证.lingya"));

    MainWindow window;
    QVERIFY(window.saveProjectTo(path));
    QVERIFY(window.renameRootTo(QStringLiteral("必须保留的未保存内容")));
    QVERIFY(QFile::remove(path)); // 仅删除受控临时文件，模拟最近文件已失效

    QMenu *recent = findRecentMenu(window);
    QVERIFY(recent != nullptr);
    QAction *entry = nullptr;
    for (QAction *action : recent->actions())
    {
        if (action->text() == QFileInfo(path).absoluteFilePath())
            entry = action;
    }
    QVERIFY(entry != nullptr);
    const QString beforeTitle = window.windowTitle();
    const auto beforeRecents = SettingsService::recentFiles();

    bool cancelDialogSeen = false;
    QTimer::singleShot(0, &window, [&cancelDialogSeen] {
        for (QWidget *top : QApplication::topLevelWidgets())
        {
            if (auto *box = qobject_cast<QMessageBox *>(top))
            {
                if (QAbstractButton *cancel = box->button(QMessageBox::Cancel))
                {
                    cancelDialogSeen = true;
                    cancel->click();
                }
                else
                {
                    box->close(); // 错误路径也结束模态框，使测试失败而非挂起
                }
            }
        }
    });
    entry->trigger();

    QVERIFY(cancelDialogSeen);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("必须保留的未保存内容"));
    QCOMPARE(window.windowTitle(), beforeTitle);
    QVERIFY(window.windowTitle().contains(QLatin1Char('*')));
    QCOMPARE(SettingsService::recentFiles(), beforeRecents);
}

void TstUi::ganttHostSwitchAndAttach()
{
    MainWindow w;
    w.show();
    QVERIFY(QTest::qWaitForWindowActive(&w));
    auto* stack = qobject_cast<QStackedWidget*>(w.centralWidget());
    QVERIFY(stack != nullptr);
    QCOMPARE(stack->currentIndex(), 0);   // 默认思维导图页

    // 视图菜单：切到甘特图占位页，再切回思维导图
    QMenu* viewMenu = nullptr;
    for (QMenu* menu : w.findChildren<QMenu*>())
        if (menu->title().contains(QStringLiteral("视图"))) viewMenu = menu;
    QVERIFY(viewMenu != nullptr);
    QAction* ganttAction = nullptr;
    QAction* mapAction = nullptr;
    for (QAction* action : viewMenu->actions()) {
        if (action->text().contains(QStringLiteral("甘特图"))) ganttAction = action;
        if (action->text().contains(QStringLiteral("思维导图"))) mapAction = action;
    }
    QVERIFY(ganttAction != nullptr);
    QVERIFY(mapAction != nullptr);
    ganttAction->trigger();
    QCOMPARE(stack->currentIndex(), 1);
    mapAction->trigger();
    QCOMPARE(stack->currentIndex(), 0);

    // 丙的接入契约：setGanttView装入后占位页被替换并切到甘特页
    auto* ganttView = new QGraphicsView();
    w.setGanttView(ganttView);
    QCOMPARE(stack->currentWidget(), qobject_cast<QWidget*>(ganttView));
    mapAction->trigger();
    QCOMPARE(stack->currentIndex(), 0);   // 思维导图页不受影响
    ganttAction->trigger();
    QCOMPARE(stack->currentWidget(), qobject_cast<QWidget*>(ganttView));
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));   // 甘特页切换不改工程

    // 同一指针重复调用：无操作且无悬空（评审发现的缺陷回归）
    w.setGanttView(ganttView);
    w.setGanttView(ganttView);
    QCOMPARE(stack->currentWidget(), qobject_cast<QWidget*>(ganttView));
    ganttAction->trigger();
    QCOMPARE(stack->currentWidget(), qobject_cast<QWidget*>(ganttView));

    // 误传画布视图与nullptr：无操作，画布仍是页0
    w.setGanttView(nullptr);
    auto* canvas = stack->widget(0);
    w.setGanttView(qobject_cast<QGraphicsView*>(canvas));
    QCOMPARE(stack->currentWidget(), qobject_cast<QWidget*>(ganttView));
    QVERIFY(stack->indexOf(canvas) == 0);   // 画布未被移出
}

void TstUi::recoverySnapshotWrittenOnlyForDirtyChangedContent()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setRecoveryRootForTest(root.path());

    QTemporaryDir saveDir;   // 正式保存目标另放一处，不混入恢复根目录
    QVERIFY(saveDir.isValid());

    MainWindow w;
    QVERIFY(!w.currentProjectId().isEmpty());

    // 干净文档不写快照（快照保护的是未保存工作，§11.3）
    QVERIFY(QMetaObject::invokeMethod(&w, "writeRecoverySnapshot"));
    QVERIFY(RecoveryService::list(root.path(), w.currentProjectId()).isEmpty());

    // 编辑后30秒定时回调会写快照（测试直接调用同一私有槽验证行为）
    QVERIFY(w.renameRootTo(QStringLiteral("快照内容一")));
    QVERIFY(QMetaObject::invokeMethod(&w, "writeRecoverySnapshot"));
    QVector<RecoveryService::SnapshotInfo> snapshots =
        RecoveryService::list(root.path(), w.currentProjectId());
    QCOMPARE(snapshots.size(), 1);

    // 内容未变化不重复写一份（§11.3“仅当内容变化时写一份”）
    QVERIFY(QMetaObject::invokeMethod(&w, "writeRecoverySnapshot"));
    snapshots = RecoveryService::list(root.path(), w.currentProjectId());
    QCOMPARE(snapshots.size(), 1);

    // 快照可读回且内容一致
    const auto loaded =
        RecoveryService::load(root.path(), snapshots.first().projectId, snapshots.first().snapshotId);
    QVERIFY(std::holds_alternative<Project>(loaded));

    // 正式保存成功后清除该工程的自建快照（两种状态分离，§11.3）
    QVERIFY(w.saveProjectTo(saveDir.filePath(QStringLiteral("已保存.lingya"))));
    QCOMPARE(RecoveryService::list(root.path(), w.currentProjectId()).size(), 0);
}

void TstUi::recoveryAdoptionGoesThroughCommandTransaction()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setRecoveryRootForTest(root.path());

    const Project recovered =
        makeRecoveredProject(QStringLiteral("恢复工程"), QStringLiteral("恢复的根主题"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), recovered)));

    MainWindow w;
    QVector<RecoveryService::SnapshotInfo> snapshots =
        RecoveryService::list(root.path(), recovered.id);
    QCOMPARE(snapshots.size(), 1);

    // 采用：整工程经CommandService事务写入唯一文档，路径与外部戳清空
    QVERIFY(w.adoptRecoverySnapshot(snapshots.first()));
    QCOMPARE(w.currentRootTitle(), QStringLiteral("恢复的根主题"));
    QVERIFY(w.windowTitle().contains(QStringLiteral("恢复工程")));   // 无路径→标题栏显示工程标题
    QVERIFY(w.windowTitle().contains(QLatin1Char('*')));             // 保存前保持脏状态

    // 采用是可撤销历史：撤销回采用前的空白工程，重做再回恢复内容
    // （证明走了命令栈而非replaceProject，撤销与重做都作用在同一事务上）
    auto *undoAction = w.findChild<QAction *>("undoEdit");
    auto *redoAction = w.findChild<QAction *>("redoEdit");
    QVERIFY(undoAction != nullptr);
    QVERIFY(redoAction != nullptr);
    QVERIFY(undoAction->isEnabled());
    undoAction->trigger();
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));
    QVERIFY(redoAction->isEnabled());
    redoAction->trigger();
    QCOMPARE(w.currentRootTitle(), QStringLiteral("恢复的根主题"));

    // 采用后快照保留：采用的内容尚未落盘，此刻崩溃须可再次恢复（无保障间隙）
    snapshots = RecoveryService::list(root.path(), recovered.id);
    QCOMPARE(snapshots.size(), 1);
    // 采用不等于正式保存：撤销后原始磁盘副本仍保护恢复内容（30秒写盘对未变化内容去重）
    QVERIFY(QMetaObject::invokeMethod(&w, "writeRecoverySnapshot"));
    QCOMPARE(RecoveryService::list(root.path(), recovered.id).size(), 1);

    // 另存成功后快照才清理（两种状态分离，§11.3）
    QTemporaryDir saveDir;
    QVERIFY(saveDir.isValid());
    QVERIFY(w.saveProjectTo(saveDir.filePath(QStringLiteral("采用后另存.lingya"))));
    QVERIFY(RecoveryService::list(root.path(), recovered.id).isEmpty());
}

void TstUi::recoveryOfferDialogAdoptAndIgnoreAll()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setRecoveryRootForTest(root.path());

    MainWindow w;
    // 无快照：启动询问不出现任何界面
    w.offerRecoverySnapshots();
    QVERIFY(findRecoveryDialog() == nullptr);

    // 有快照：弹出预览对话框，未选中时采用按钮禁用
    const Project pending =
        makeRecoveredProject(QStringLiteral("待恢复工程"), QStringLiteral("待恢复的根主题"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), pending)));
    w.offerRecoverySnapshots();
    RecoveryDialog* dialog = findRecoveryDialog();
    QVERIFY(dialog != nullptr);   // open()模态但非阻塞，测试可继续驱动
    QAbstractButton* adoptButton = findButton(*dialog, QStringLiteral("采用"));
    QVERIFY(adoptButton != nullptr);
    QVERIFY(!adoptButton->isEnabled());

    // 选中第一条：预览加载通过校验，采用可用；点击采用→经事务写入当前文档
    auto* list = dialog->findChild<QListWidget*>();
    QVERIFY(list != nullptr);
    list->setCurrentRow(0);
    QVERIFY(adoptButton->isEnabled());
    adoptButton->click();
    QCOMPARE(w.currentRootTitle(), QStringLiteral("待恢复的根主题"));
    // 采用后快照保留：采用的内容尚未另存，崩溃时仍可再次恢复（另存/放弃时才清理）
    QCOMPARE(RecoveryService::list(root.path(), pending.id).size(), 1);   // 正式保存前保留

    // 另一份快照：选“全部不采用”→自建快照清除，当前文档不受影响
    const Project another =
        makeRecoveredProject(QStringLiteral("另一工程"), QStringLiteral("另一根主题"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), another)));
    w.offerRecoverySnapshots();
    dialog = findRecoveryDialog();
    QVERIFY(dialog != nullptr);
    QAbstractButton* ignoreButton = findButton(*dialog, QStringLiteral("全部不采用"));
    QVERIFY(ignoreButton != nullptr);
    ignoreButton->click();
    QVERIFY(RecoveryService::list(root.path(), another.id).isEmpty());
    QCOMPARE(w.currentRootTitle(), QStringLiteral("待恢复的根主题")); // 文档不被误改
}

void TstUi::recoveryAdoptionFromOpenedFileRefreshesTitle()
{
    QTemporaryDir root;
    QTemporaryDir files;
    QVERIFY(root.isValid());
    QVERIFY(files.isValid());
    MainWindow::setRecoveryRootForTest(root.path());
    const Project recovered =
        makeRecoveredProject(QStringLiteral("恢复后的工程"), QStringLiteral("恢复后的主题"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), recovered)));
    MainWindow window;
    QVERIFY(window.saveProjectTo(files.filePath(QStringLiteral("原先打开的文件.lingya"))));
    QVERIFY(window.windowTitle().contains(QStringLiteral("原先打开的文件")));
    QVERIFY(window.adoptRecoverySnapshot(RecoveryService::list(root.path(), recovered.id).first()));
    QCOMPARE(window.windowTitle(), QStringLiteral("恢复后的工程 * - 灵芽思维"));
    QCOMPARE(window.currentRootTitle(), QStringLiteral("恢复后的主题"));
}

void TstUi::recoveryAdoptionSurvivesRestartAndFailedSave()
{
    QTemporaryDir root;
    QTemporaryDir files;
    QVERIFY(root.isValid());
    QVERIFY(files.isValid());
    MainWindow::setRecoveryRootForTest(root.path());
    const Project recovered =
        makeRecoveredProject(QStringLiteral("再次启动恢复"), QStringLiteral("不能只保存在内存"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), recovered)));
    const auto snapshot = RecoveryService::list(root.path(), recovered.id).first();
    {
        MainWindow first;
        QVERIFY(first.adoptRecoverySnapshot(snapshot));
        // 不发送正常关闭事件、不触发下一次定时写盘，模拟内存实例直接消失后的磁盘状态。
        QCOMPARE(RecoveryService::list(root.path(), recovered.id).size(), 1);
    }
    MainWindow restarted;
    const auto pending = RecoveryService::list(root.path(), recovered.id);
    QCOMPARE(pending.size(), 1);
    QVERIFY(restarted.adoptRecoverySnapshot(pending.first()));
    QCOMPARE(restarted.currentRootTitle(), QStringLiteral("不能只保存在内存"));

    const QString blocked = files.filePath(QStringLiteral("同名目录.lingya"));
    QVERIFY(QDir().mkpath(blocked));
    autoCloseMessageBoxes();
    QVERIFY(!restarted.saveProjectTo(blocked));
    QCOMPARE(RecoveryService::list(root.path(), recovered.id).size(), 1);
    QVERIFY(restarted.windowTitle().contains(QLatin1Char('*')));

    const QString saved = files.filePath(QStringLiteral("正式保存.lingya"));
    QVERIFY(restarted.saveProjectTo(saved));
    QVERIFY(RecoveryService::list(root.path(), recovered.id).isEmpty());
    const auto loaded = FileService::load(saved);
    QVERIFY(std::holds_alternative<Project>(loaded));
    QCOMPARE(std::get<Project>(loaded).id, recovered.id);
}

void TstUi::recoveryOpeningAnotherProjectClearsSnapshotStatus()
{
    QTemporaryDir root;
    QTemporaryDir files;
    QVERIFY(root.isValid());
    QVERIFY(files.isValid());
    MainWindow::setRecoveryRootForTest(root.path());
    MainWindow window;
    QVERIFY(window.renameRootTo(QStringLiteral("上一工程的未保存主题")));
    QVERIFY(QMetaObject::invokeMethod(&window, "writeRecoverySnapshot"));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("自动备份")));
    const QString another = files.filePath(QStringLiteral("另一工程.lingya"));
    QVERIFY(std::holds_alternative<qint64>(
        FileService::save(another, ProjectFactory::createMindmap(QStringLiteral("另一工程")))));
    QVERIFY(window.openFile(another));
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("自动备份")));
}

void TstUi::recoveryProcessCrashEndToEnd()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setRecoveryRootForTest(root.path());

    // 子进程阶段：真实进程编辑→写快照→硬退出（模拟崩溃，无析构无保存）
    QProcess child;
    child.setProgram(QCoreApplication::applicationFilePath());
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LINGYA_E2E_PHASE"), QStringLiteral("1"));
    environment.insert(QStringLiteral("LINGYA_E2E_ROOT"), root.path());
    child.setProcessEnvironment(environment);
    child.start();
    QVERIFY(child.waitForStarted(10000));
    QVERIFY(child.waitForFinished(60000));
    QCOMPARE(child.exitCode(), 1);   // 约定的“崩溃”退出码；2=子阶段自检失败
    const QString output = QString::fromUtf8(child.readAllStandardOutput());
    const QString marker = QStringLiteral("LINGYA_E2E_PROJECT=");
    const int at = output.indexOf(marker);
    QVERIFY(at >= 0);
    const QString projectId =
        output.mid(at + marker.size()).section(QLatin1Char('\n'), 0, 0).trimmed();
    QVERIFY(!projectId.isEmpty());

    // 父阶段：重启后的新实例发现快照，预览并采用
    MainWindow window;
    QCOMPARE(RecoveryService::list(root.path(), projectId).size(), 1);
    window.offerRecoverySnapshots();
    RecoveryDialog* dialog = findRecoveryDialog();
    QVERIFY(dialog != nullptr);
    auto* list = dialog->findChild<QListWidget*>();
    QVERIFY(list != nullptr);
    list->setCurrentRow(0);
    QAbstractButton* adoptButton = findButton(*dialog, QStringLiteral("采用"));
    QVERIFY(adoptButton != nullptr);
    adoptButton->click();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("崩溃链路内容"));
    QVERIFY(window.windowTitle().contains(QLatin1Char('*')));   // 保存前保持脏状态

    // 采用是可撤销事务：撤销回空白，重做回恢复内容（§4.4-C3补重做）
    auto *undoAction = window.findChild<QAction *>("undoEdit");
    auto *redoAction = window.findChild<QAction *>("redoEdit");
    QVERIFY(undoAction != nullptr && redoAction != nullptr);
    undoAction->trigger();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("中心主题"));
    redoAction->trigger();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("崩溃链路内容"));

    // C1：采用后未另存时快照保留，此刻崩溃仍可再次恢复
    QCOMPARE(RecoveryService::list(root.path(), projectId).size(), 1);

    // 另存为落盘后快照清除；关闭重开核对最终内容一致
    QTemporaryDir saveDir;
    QVERIFY(saveDir.isValid());
    QVERIFY(window.saveProjectTo(saveDir.filePath(QStringLiteral("崩溃恢复落盘.lingya"))));
    QVERIFY(RecoveryService::list(root.path(), projectId).isEmpty());
    MainWindow reopened;
    QVERIFY(reopened.openFile(saveDir.filePath(QStringLiteral("崩溃恢复落盘.lingya"))));
    QCOMPARE(reopened.currentRootTitle(), QStringLiteral("崩溃链路内容"));
}

void TstUi::outlineEditingRoundTrip()
{
    MainWindow window;
    if (!qEnvironmentVariableIsEmpty("LINGYA_UI_CAPTURE"))
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    QVERIFY(outline != nullptr);
    auto *add = window.findChild<QAction *>(QStringLiteral("addChildTopic"));
    auto *rename = window.findChild<QAction *>(QStringLiteral("renameTopic"));
    QVERIFY(add != nullptr && rename != nullptr);
    const ID rootId = outline->currentItem()->data(0, Qt::UserRole).toString();
    add->trigger();
    answerCanvasTitle(window, QStringLiteral("第一层中文"));
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("第一层中文"));
    QCOMPARE(outline->currentItem()->parent()->data(0, Qt::UserRole).toString(), rootId);
    const ID childId = outline->currentItem()->data(0, Qt::UserRole).toString();
    QTest::keyClick(outline, Qt::Key_Tab);
    answerCanvasTitle(window, QStringLiteral("第二层中文"));
    QCOMPARE(outline->currentItem()->parent()->data(0, Qt::UserRole).toString(), childId);
    rename->trigger();
    answerCanvasTitle(window, QStringLiteral("改名后的第二层"));
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("改名后的第二层"));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("第二层中文"));
    QTest::keyClick(&window, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("改名后的第二层"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("多级编辑.lingya"));
    QVERIFY(window.saveProjectTo(path));
    const QString capture = qEnvironmentVariable("LINGYA_UI_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(window.grab().save(capture));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    auto *tree = reopened.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    QCOMPARE(tree->topLevelItemCount(), 1);
    QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QStringLiteral("第一层中文"));
    QCOMPARE(tree->topLevelItem(0)->child(0)->child(0)->text(0), QStringLiteral("改名后的第二层"));
}

void TstUi::outlineCancelAndUndoSelection()
{
    MainWindow window;
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *add = window.findChild<QAction *>(QStringLiteral("addChildTopic"));
    QVERIFY(outline && document && commands && add);
    const qint64 revision = document->sessionRevision();
    add->trigger();
    answerCanvasTitle(window, QStringLiteral("取消的内容"), false);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!document->isModified());
    QVERIFY(!commands->canUndo());
    add->trigger();
    answerCanvasTitle(window, QStringLiteral("新增后撤销"));
    QVERIFY(outline->currentItem()->parent() != nullptr);
    commands->undo();
    QCOMPARE(outline->currentItem(), outline->topLevelItem(0));
    QCOMPARE(outline->topLevelItem(0)->childCount(), 0);
    commands->redo();
    QCOMPARE(outline->topLevelItem(0)->childCount(), 1);
    // 选择和展开不修改文档；预览必须对应新选中的节点。
    const qint64 beforeSelection = document->sessionRevision();
    outline->setCurrentItem(outline->topLevelItem(0)->child(0));
    outline->collapseAll();
    QCOMPARE(document->sessionRevision(), beforeSelection);
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QCOMPARE(view->scene()->selectedItems().size(), 1);
    QCOMPARE(view->scene()->selectedItems().first()->toolTip(), QStringLiteral("新增后撤销"));
}

void TstUi::rootRenameUsesSharedRulesAndTaskLinkage()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    QVERIFY(document && commands);
    const auto &sheet = std::get<TreeSheet>(document->project().sheets.first());
    TaskCommands tasks(commands, document);
    const auto linked = tasks.linkTask(sheet.id, sheet.rootId);
    QVERIFY(std::holds_alternative<ID>(linked));
    QVERIFY(window.renameRootTo(QStringLiteral("  同步中文标题  ")));
    QCOMPARE(window.currentRootTitle(), QStringLiteral("同步中文标题"));
    QCOMPARE(document->project().tasks.first().title, window.currentRootTitle());
    const qint64 revision = document->sessionRevision();
    QVERIFY(window.renameRootTo(QStringLiteral("同步中文标题")));
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(window.renameRootTo(QStringLiteral("   ")));
    QCOMPARE(window.currentRootTitle(), QStringLiteral("未命名主题"));
    commands->undo();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("同步中文标题"));
    QCOMPARE(document->project().tasks.first().title, window.currentRootTitle());
    autoCloseMessageBoxes();
    QVERIFY(!window.renameRootTo(QString(2001, QChar(0x4e2d))));
    QCOMPARE(document->project().tasks.first().title, QStringLiteral("同步中文标题"));
}

void TstUi::nodeMetadataSurvivesEditorAndFileRoundTrip()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *add = window.findChild<QAction *>(QStringLiteral("addChildTopic"));
    QVERIFY(document && commands && outline && add);
    const auto initialSheet = std::get<TreeSheet>(document->project().sheets.first());
    const ID sheetId = initialSheet.id;
    const ID rootId = initialSheet.rootId;
    NodeCommands nodes(commands, document);
    NodeMetaUpdate metadata;
    metadata.note = QStringLiteral("编辑后仍需保留的多行备注\n第二行中文");
    metadata.iconId = QStringLiteral("idea");
    metadata.link = QStringLiteral("https://example.org/course");
    metadata.tags = QStringList{QStringLiteral("课程"), QStringLiteral("待复习")};
    QVERIFY(std::holds_alternative<bool>(nodes.updateNodeMeta(sheetId, rootId, metadata)));
    NodeStyleOverride style;
    style.fill = QStringLiteral("#247A62");
    style.fontSize = 24;
    style.bold = true;
    QVERIFY(std::holds_alternative<bool>(nodes.setStyle(sheetId, rootId, style)));

    // 通过既有窗口入口改名、撤销重做及新增撤销，验证消费者不重建或丢弃其它字段。
    const QString originalTitle = window.currentRootTitle();
    QVERIFY(window.renameRootTo(QStringLiteral("带元数据的主题")));
    commands->undo();
    QCOMPARE(window.currentRootTitle(), originalTitle);
    commands->redo();
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("带元数据的主题"));
    add->trigger();
    answerCanvasTitle(window, QStringLiteral("临时子主题"));
    QCOMPARE(outline->currentItem()->parent()->data(0, Qt::UserRole).toString(), rootId);
    commands->undo();
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), rootId);
    QCOMPARE(outline->topLevelItem(0)->childCount(), 0);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("元数据兼容.lingya"));
    QVERIFY(window.saveProjectTo(path));
    const auto loaded = FileService::load(path);
    QVERIFY(std::holds_alternative<Project>(loaded));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(loaded)),
             ProjectJson::toJson(document->project()));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    auto *reopenedDocument = reopened.findChild<ProjectDocument *>();
    auto *view = reopened.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QVERIFY(reopenedDocument && view);
    QCOMPARE(ProjectJson::toJson(reopenedDocument->project()),
             ProjectJson::toJson(document->project()));
    const auto root =
        std::get<TreeSheet>(reopenedDocument->project().sheets.first()).nodes.value(rootId);
    QCOMPARE(root.title, QStringLiteral("带元数据的主题"));
    QCOMPARE(root.note, *metadata.note);
    QVERIFY(root.iconId == metadata.iconId);
    QVERIFY(root.link == metadata.link);
    QCOMPARE(root.tags, *metadata.tags);
    QVERIFY(root.style.fill == style.fill);
    QVERIFY(root.style.fontSize == style.fontSize);
    QVERIFY(root.style.bold == style.bold);
    QCOMPARE(canvasNodes(view).size(), 1);
    QVERIFY(canvasNodes(view).contains(rootId));
    // 此处仅验证数据保留与M1画布仍可用，不断言尚未接线的M2样式绘制。
}

void TstUi::nodeMetadataNoOpKeepsWindowClean()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QVERIFY(document && commands && outline && view);
    const auto initialSheet = std::get<TreeSheet>(document->project().sheets.first());
    const ID sheetId = initialSheet.id;
    const ID rootId = initialSheet.rootId;
    NodeCommands nodes(commands, document);
    NodeMetaUpdate metadata;
    metadata.note = QStringLiteral("原有备注");
    metadata.tags = QStringList{QStringLiteral("保留标签")};
    QVERIFY(std::holds_alternative<bool>(nodes.updateNodeMeta(sheetId, rootId, metadata)));
    NodeStyleOverride style;
    style.fill = QStringLiteral("#247A62");
    QVERIFY(std::holds_alternative<bool>(nodes.setStyle(sheetId, rootId, style)));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(window.saveProjectTo(dir.filePath(QStringLiteral("无操作基线.lingya"))));
    const auto saved = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changed(document, &ProjectDocument::changed);
    NodeItem *const visibleRoot = canvasNodes(view).value(rootId);
    QVERIFY(visibleRoot);
    QVERIFY(std::holds_alternative<bool>(nodes.updateNodeMeta(sheetId, rootId, metadata)));
    QVERIFY(std::holds_alternative<bool>(nodes.setStyle(sheetId, rootId, style)));
    QCOMPARE(changed.count(), 0);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!document->isModified());
    QCOMPARE(ProjectJson::toJson(document->project()), saved);
    QCOMPARE(canvasNodes(view).value(rootId), visibleRoot);

    NodeMetaUpdate patch;
    patch.note = QStringLiteral("仅改备注");
    QVERIFY(std::holds_alternative<bool>(nodes.updateNodeMeta(sheetId, rootId, patch)));
    QCOMPARE(changed.count(), 1);
    QVERIFY(document->isModified());
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), rootId);
    QCOMPARE(view->scene()->selectedItems().size(), 1);
    const auto changedRoot =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(rootId);
    QCOMPARE(changedRoot.note, *patch.note);
    QCOMPARE(changedRoot.tags, *metadata.tags);
    QVERIFY(changedRoot.style.fill == style.fill);
    commands->undo();
    QCOMPARE(changed.count(), 2);
    const auto restored =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(rootId);
    QCOMPARE(restored.note, *metadata.note);
    QCOMPARE(restored.tags, *metadata.tags);
    QVERIFY(restored.style.fill == style.fill);
    // 一次撤销直接恢复真实补丁前的备注，证明两次无操作没有占据历史栈顶。
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), rootId);
    QVERIFY(canvasNodes(view).contains(rootId));
}

void TstUi::nodePropertiesEditClearUndoAndRoundTrip()
{
    MainWindow window;
    if (!qEnvironmentVariableIsEmpty("LINGYA_PROPERTIES_CAPTURE"))
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeProperties"));
    auto *open = window.findChild<QAction *>(QStringLiteral("openNodeLink"));
    QVERIFY(document && commands && outline && view && edit && open);
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const ID branchId = canvasId(QStringLiteral("branch-0"));
    tree.nodes[branchId].tags = {QStringLiteral("保留原标签")};
    tree.nodes[branchId].style.fill = QStringLiteral("#247A62");
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    outline->setCurrentItem(outline->topLevelItem(0)->child(0));
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), branchId);
    QVERIFY(!open->isEnabled());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changed(document, &ProjectDocument::changed);
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            auto *icons = dialog->findChild<QComboBox *>(QStringLiteral("nodeIcon"));
            auto *note = dialog->findChild<QPlainTextEdit *>(QStringLiteral("nodeNote"));
            auto *link = dialog->findChild<QLineEdit *>(QStringLiteral("nodeLink"));
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            QVERIFY(icons && note && link && buttons);
            icons->setCurrentIndex(icons->findData(QStringLiteral("star")));
            note->setPlainText(QStringLiteral("属性里的中文备注\n第二行"));
            link->setText(QStringLiteral("https://example.org/topic"));
            const QString capture = qEnvironmentVariable("LINGYA_PROPERTIES_CAPTURE");
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(capture));
            buttons->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(changed.count(), 1);
    QCOMPARE(document->sessionRevision(), revision + 1);
    const auto edited =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(branchId);
    QCOMPARE(edited.note, QStringLiteral("属性里的中文备注\n第二行"));
    QVERIFY(edited.iconId == std::optional<QString>(QStringLiteral("star")));
    QVERIFY(edited.link == std::optional<QString>(QStringLiteral("https://example.org/topic")));
    QCOMPARE(edited.tags, QStringList{QStringLiteral("保留原标签")});
    QVERIFY(edited.style.fill == tree.nodes.value(branchId).style.fill);
    QVERIFY(open->isEnabled());
    LinkReceiver receiver;
    QDesktopServices::setUrlHandler(QStringLiteral("https"), &receiver, "open");
    const auto restoreUrlHandler =
        qScopeGuard([] { QDesktopServices::unsetUrlHandler(QStringLiteral("https")); });
    open->trigger();
    QCOMPARE(receiver.count, 1);
    QCOMPARE(receiver.last, QUrl(*edited.link));

    // 三字段同一事务，撤销一次全部恢复；选择与未编辑字段保持。
    commands->undo();
    const auto undone =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(branchId);
    QVERIFY(undone.note.isEmpty() && !undone.iconId && !undone.link);
    QVERIFY(!commands->canUndo());
    QVERIFY(!open->isEnabled());
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), branchId);
    commands->redo();
    const QString canvasCapture = qEnvironmentVariable("LINGYA_PROPERTIES_CANVAS_CAPTURE");
    if (!canvasCapture.isEmpty())
    {
        window.show();
        QTest::qWait(20);
        QVERIFY(window.grab().save(canvasCapture));
    }
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QComboBox *>(QStringLiteral("nodeIcon"))->setCurrentIndex(0);
            dialog->findChild<QPlainTextEdit *>(QStringLiteral("nodeNote"))->clear();
            dialog->findChild<QLineEdit *>(QStringLiteral("nodeLink"))->clear();
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    const auto cleared =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(branchId);
    QVERIFY(cleared.note.isEmpty() && !cleared.iconId && !cleared.link);
    commands->undo();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("主题属性.lingya"));
    QVERIFY(window.saveProjectTo(path));
    const auto loaded = FileService::load(path);
    QVERIFY(std::holds_alternative<Project>(loaded));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(loaded)),
             ProjectJson::toJson(document->project()));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    auto *reopenedDocument = reopened.findChild<ProjectDocument *>();
    QVERIFY(reopenedDocument);
    QCOMPARE(ProjectJson::toJson(reopenedDocument->project()),
             ProjectJson::toJson(document->project()));
    auto *reopenedView = reopened.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QVERIFY(reopenedView);
    QCOMPARE(canvasNodes(reopenedView).size(), canvasNodes(view).size());
    const auto originalItems = canvasNodes(view);
    const auto reopenedItems = canvasNodes(reopenedView);
    for (auto it = originalItems.constBegin(); it != originalItems.constEnd(); ++it)
    {
        // 保存前后按相同图标/字体测量，布局坐标和尺寸一致。
        QVERIFY(canvasNodes(reopenedView).contains(it.key()));
        QCOMPARE(canvasNodes(reopenedView).value(it.key())->boundingRect(),
                 it.value()->boundingRect());
        QCOMPARE(canvasNodes(reopenedView).value(it.key())->pos(), it.value()->pos());
    }
}

void TstUi::nodePropertiesCancelInvalidAndUnknownIcon()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeProperties"));
    QVERIFY(document && commands && edit);
    Project project = canvasProject();
    auto &sheet = std::get<TreeSheet>(project.sheets.first());
    sheet.nodes[sheet.rootId].iconId = QStringLiteral("future-icon");
    sheet.nodes[sheet.rootId].note = QStringLiteral("原备注");
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changed(document, &ProjectDocument::changed);
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QPlainTextEdit *>(QStringLiteral("nodeNote"))
                ->setPlainText(QStringLiteral("取消的修改"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
        });
    edit->trigger();
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            auto *icons = dialog->findChild<QComboBox *>(QStringLiteral("nodeIcon"));
            QCOMPARE(icons->currentData().toString(), QStringLiteral("future-icon"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QLineEdit *>(QStringLiteral("nodeLink"))
                ->setText(QStringLiteral("javascript:alert(1)"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(dialog->findChild<QLabel *>(QStringLiteral("nodeMetadataError"))
                        ->text()
                        .contains(QStringLiteral("http")));
        });
    edit->trigger();
    answerNodeProperties(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QPlainTextEdit *>(QStringLiteral("nodeNote"))
                ->setPlainText(QString(20001, QChar(0x4e2d)));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(!dialog->findChild<QLabel *>(QStringLiteral("nodeMetadataError"))
                         ->text()
                         .isEmpty());
        });
    edit->trigger();
    QCOMPARE(changed.count(), 0);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(!document->isModified());
    QVERIFY(!commands->canUndo());
}

void TstUi::nodeIconResourcesAndMeasurement()
{
    const QStringList ids{QStringLiteral("idea"), QStringLiteral("star"), QStringLiteral("check")};
    for (const QString &id : ids)
    {
        // 运行资源必须能用Qt内置PNG解码，不依赖团队未统一安装的Svg插件。
        QFile resource(QStringLiteral(":/lingya/icons/%1.png").arg(id));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray bytes = resource.readAll();
        QVERIFY(bytes.startsWith(QByteArray::fromHex("89504e470d0a1a0a")));
        const QImage raster = QImage::fromData(bytes, "PNG");
        QCOMPARE(raster.size(), QSize(64, 64));
        const auto icon = NodeItem::iconForId(id);
        QVERIFY(!icon.isNull());
        const auto pixmap = icon.pixmap(20, 20);
        QVERIFY(!pixmap.isNull());
        bool visible = false;
        const auto image = pixmap.toImage();
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                visible |= qAlpha(image.pixel(x, y)) != 0;
        QVERIFY(visible);
    }
    QVERIFY(NodeItem::iconForId(QStringLiteral("future-icon")).isNull());
    QVERIFY(NodeItem::iconForId(QStringLiteral("https://example.org/icon.svg")).isNull());
    QVERIFY(NodeItem::iconForId(QStringLiteral("D:/untrusted/icon.svg")).isNull());
    QFont font(QStringLiteral("Microsoft YaHei"));
    font.setPixelSize(16);
    const QString title = QStringLiteral("图标和长中文测量") + QString(200, QChar(0x4e2d));
    const NodeItem plain(title, font);
    const NodeItem decorated(title, font, nullptr, QStringLiteral("idea"));
    const QFontMetricsF metrics(font);
    const auto text =
        metrics.boundingRect(QRectF(0, 0, decorated.nodeRect().width() - 32 - 28, 100000),
                             Qt::AlignCenter | Qt::TextWrapAnywhere, title);
    QVERIFY(decorated.nodeRect().height() >= text.height() + 32);
    QVERIFY(decorated.nodeRect().height() >= plain.nodeRect().height());
}

void TstUi::ganttLazyLoadRefreshAndUndo()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *action = window.findChild<QAction *>(QStringLiteral("showGantt"));
    QVERIFY(document && commands && action);
    action->trigger();
    auto *view = window.findChild<GanttView *>();
    QVERIFY(view != nullptr);
    action->trigger();
    QCOMPARE(window.findChildren<GanttView *>().size(), 1);
    TaskCommands tasks(commands, document);
    QVERIFY(std::holds_alternative<ID>(tasks.addTask(QStringLiteral("排期任务"))));
    Task scheduled = document->project().tasks.first();
    scheduled.startDate = QDate(2026, 10, 25);
    scheduled.endDate = QDate(2026, 10, 28);
    QVERIFY(std::holds_alternative<bool>(tasks.updateTask(scheduled)));
    QCOMPARE(view->tasks().size(), 1);
    QCOMPARE(view->tasks().first().endDate, scheduled.endDate);
    QVERIFY(!view->scene()->items().isEmpty());
    commands->undo();
    QVERIFY(!view->tasks().first().startDate.has_value());
    commands->undo();
    QVERIFY(view->tasks().isEmpty());
    commands->redo();
    QCOMPARE(view->tasks().size(), 1);
}

void TstUi::previewZoomAndLongTitle()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *zoomIn = window.findChild<QAction *>(QStringLiteral("zoomIn"));
    auto *zoomOut = window.findChild<QAction *>(QStringLiteral("zoomOut"));
    QVERIFY(document && view && zoomIn && zoomOut);
    const qint64 revision = document->sessionRevision();
    for (int i = 0; i < 30; ++i)
        zoomIn->trigger();
    QCOMPARE(view->transform().m11(), 2.0);
    for (int i = 0; i < 40; ++i)
        zoomOut->trigger();
    QCOMPARE(view->transform().m11(), 0.25);
    QCOMPARE(document->sessionRevision(), revision);
    QFont font(QStringLiteral("Microsoft YaHei"));
    font.setPixelSize(16);
    NodeItem shortNode(QStringLiteral("短标题"), font);
    const QString title = QString(200, QChar(0x4e2d)) + QStringLiteral("\n末行");
    NodeItem longNode(title, font);
    QCOMPARE(longNode.toolTip(), title);
    QVERIFY(longNode.boundingRect().height() > shortNode.boundingRect().height());
    QVERIFY(longNode.nodeRect().width() <= 280);
    QVERIFY(longNode.boundingRect().contains(longNode.nodeRect().adjusted(-4, -4, 4, 4)));
}

void TstUi::treeCanvasNodesEdgesSelectionAndRename()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Project project = canvasProject();
    const auto &sheet = std::get<TreeSheet>(project.sheets.first());
    const ID rootId = sheet.rootId;
    const QString path = dir.filePath(QStringLiteral("双侧整树.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    QVERIFY(std::holds_alternative<Project>(FileService::load(path)));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QVERIFY(window.openFile(path));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *document = window.findChild<ProjectDocument *>();
    auto nodes = canvasNodes(view);
    QCOMPARE(nodes.size(), 7);
    QCOMPARE(nodes.value(rootId)->pos(), QPointF(0, 0));
    QVERIFY(nodes.value(canvasId(QStringLiteral("branch-0")))->pos().x() > 0);
    QVERIFY(nodes.value(canvasId(QStringLiteral("branch-1")))->pos().x() < 0);
    int edgeCount = 0;
    for (QGraphicsItem *item : view->scene()->items())
    {
        if (auto *edge = dynamic_cast<QGraphicsPathItem *>(item);
            edge && !item->data(NodeItem::kFoldRole).isValid())
        {
            ++edgeCount;
            QVERIFY(edge->zValue() < 0);
            QVERIFY(edge->acceptedMouseButtons() == Qt::NoButton);
            const QPainterPath line = edge->path();
            QVERIFY(!line.isEmpty());
            int endpoints = 0;
            for (NodeItem *node : nodes)
            {
                const auto first = line.elementAt(0);
                const auto last = line.elementAt(line.elementCount() - 1);
                const QRectF rect = node->sceneBoundingRect();
                if (rect.contains(QPointF(first.x, first.y)))
                    ++endpoints;
                if (rect.contains(QPointF(last.x, last.y)))
                    ++endpoints;
            }
            QCOMPARE(endpoints, 2);
        }
    }
    QCOMPARE(edgeCount, 6);
    const qint64 revision = document->sessionRevision();
    auto *leaf = outline->topLevelItem(0)->child(0)->child(1);
    outline->setCurrentItem(leaf);
    const ID leafId = leaf->data(0, Qt::UserRole).toString();
    QCOMPARE(view->scene()->selectedItems().size(), 1);
    QCOMPARE(dynamic_cast<NodeItem *>(view->scene()->selectedItems().first())->nodeId(), leafId);
    window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
    QCoreApplication::processEvents();
    auto *otherBranch = nodes.value(canvasId(QStringLiteral("branch-1")));
    view->ensureVisible(otherBranch);
    const QPoint click = view->mapFromScene(otherBranch->pos());
    QVERIFY(view->viewport()->rect().contains(click));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, click);
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(),
             canvasId(QStringLiteral("branch-1")));
    QCOMPARE(document->sessionRevision(), revision);
    QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, click);
    answerCanvasTitle(window, QStringLiteral("画布双击改名"));
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("画布双击改名"));
    auto *commands = window.findChild<CommandService *>();
    commands->undo();
    QCOMPARE(canvasNodes(view).value(canvasId(QStringLiteral("branch-1")))->toolTip(),
             QStringLiteral("阶段2"));
    commands->redo();
    QCOMPARE(canvasNodes(view).value(canvasId(QStringLiteral("branch-1")))->toolTip(),
             QStringLiteral("画布双击改名"));
    // 视图切换及窗口缩放后，定位仍指向所选节点。
    view->centerOn(10000, 10000);
    window.findChild<QAction *>(QStringLiteral("locateTopic"))->trigger();
    QVERIFY(view->viewport()->rect().contains(
        view->mapFromScene(canvasNodes(view).value(canvasId(QStringLiteral("branch-1")))->pos())));
    const QString capture = qEnvironmentVariable("LINGYA_TREE_CAPTURE");
    if (!capture.isEmpty())
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
        window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
        QVERIFY(window.grab().save(capture));
    }
}

void TstUi::fishboneCanvasUsesFishboneLayout()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project project = fishboneProject(2, 3, true);
    const auto &sheet = std::get<TreeSheet>(project.sheets.first());
    const ID rootId = sheet.rootId;
    QVector<QPair<int, ID>> categories;
    for (auto it = sheet.nodes.constBegin(); it != sheet.nodes.constEnd(); ++it)
        if (it.value().parentId == rootId)
            categories.append({it.value().order, it.key()});
    std::sort(categories.begin(), categories.end());
    QCOMPARE(categories.size(), 6);
    const QString path = dir.filePath(QStringLiteral("鱼骨画布.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QVERIFY(window.openFile(path));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto nodes = canvasNodes(view);
    // 31个节点中第3类折叠，隐藏其4个原因；鱼头固定原点，其余全部在鱼头左侧。
    QCOMPARE(nodes.size(), 27);
    QCOMPARE(nodes.value(rootId)->pos(), QPointF(0, 0));
    for (auto it = nodes.constBegin(); it != nodes.constEnd(); ++it)
        if (it.key() != rootId)
            QVERIFY2(it.value()->pos().x() < 0, qPrintable(it.value()->toolTip()));
    for (int i = 0; i < categories.size(); ++i)
    {
        const NodeItem *category = nodes.value(categories.at(i).second);
        QVERIFY(category != nullptr);
        QVERIFY(i % 2 == 0 ? category->pos().y() < 0 : category->pos().y() > 0);
        if (i > 1)
            QVERIFY(category->pos().x() < nodes.value(categories.at(i - 2).second)->pos().x());
    }
    QVERIFY(!nodes.contains(canvasId(QStringLiteral("fish-2-0-0"))));
    QVERIFY(nodes.contains(canvasId(QStringLiteral("fish-0-0-2"))));
    // 主骨1 + 类别斜骨6 + 可见原因20。
    verifyFishboneGeometry(view, 27);
    bool spineFound = false;
    for (QGraphicsItem *item : view->scene()->items())
        if (auto *edge = dynamic_cast<QGraphicsPathItem *>(item);
            edge && !item->data(NodeItem::kFoldRole).isValid())
        {
            const QRectF bounds = edge->path().boundingRect();
            if (bounds.height() == 0 && bounds.width() > 0 && bounds.top() == 0)
                spineFound = true;
        }
    QVERIFY(spineFound);
    QVERIFY(window.statusBar()->currentMessage().startsWith(QStringLiteral("鱼骨图")));

    // 画布选择、双击改名、撤销与普通导图一致；改名后重新布局仍无重叠。
    const ID reasonId = canvasId(QStringLiteral("fish-1-0-0"));
    window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
    QCoreApplication::processEvents();
    // 适应保留 75% 的阅读比例，大图平移到需要操作的主题。
    view->ensureVisible(nodes.value(reasonId));
    const QPoint click = view->mapFromScene(nodes.value(reasonId)->pos());
    QVERIFY(view->viewport()->rect().contains(click));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, click);
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), reasonId);
    QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, click);
    answerCanvasTitle(window, QStringLiteral("鱼骨原因改为一段更长的中文标题用于重新布局"));
    QCOMPARE(canvasNodes(view).value(reasonId)->toolTip(),
             QStringLiteral("鱼骨原因改为一段更长的中文标题用于重新布局"));
    verifyFishboneGeometry(view, 27);
    window.findChild<CommandService *>()->undo();
    QCOMPARE(canvasNodes(view).value(reasonId)->toolTip(), QStringLiteral("原因1-0-0"));

    // 同一文件另开窗口，布局逐值相同（确定性）。
    MainWindow again;
    QVERIFY(again.openFile(path));
    const auto reopened =
        canvasNodes(again.findChild<QGraphicsView *>(QStringLiteral("topicPreview")));
    const auto current = canvasNodes(view);
    QCOMPARE(reopened.size(), current.size());
    for (auto it = current.constBegin(); it != current.constEnd(); ++it)
        QCOMPARE(reopened.value(it.key())->pos(), it.value()->pos());
}

void TstUi::fishboneCanvasDeepWideNoOverlap()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // 6类 × (6层原因链 + 2个单层原因)：55个节点全部可见。
    const QString path = dir.filePath(QStringLiteral("深层鱼骨.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, fishboneProject(3, 6, false))));
    MainWindow window;
    QVERIFY(window.openFile(path));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QCOMPARE(canvasNodes(view).size(), 55);
    verifyFishboneGeometry(view, 55);
    const QString capture = qEnvironmentVariable("LINGYA_FISHBONE_CAPTURE");
    if (!capture.isEmpty())
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
        window.resize(1600, 900);
        window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
        QVERIFY(window.grab().save(capture));
    }

    // 普通导图仍走双侧TreeLayout：同结构改为mindmap时右侧有分支。
    Project mindmap = fishboneProject(1, 1, false);
    auto &sheet = std::get<TreeSheet>(mindmap.sheets.first());
    sheet.kind = QStringLiteral("mindmap");
    sheet.layout = QStringLiteral("bilateral");
    const QString mindPath = dir.filePath(QStringLiteral("同结构导图.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(mindPath, mindmap)));
    QVERIFY(window.openFile(mindPath));
    bool rightSide = false;
    for (NodeItem *node : canvasNodes(view))
        rightSide = rightSide || node->pos().x() > 0;
    QVERIFY(rightSide);
    QVERIFY(window.statusBar()->currentMessage().startsWith(QStringLiteral("思维导图")));
}

void TstUi::treeCanvasHundredNodesRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Project project = canvasProject(9, 10);
    auto &sheet = std::get<TreeSheet>(project.sheets.first());
    sheet.nodes[canvasId(QStringLiteral("leaf-0-0"))].title =
        QString(120, QChar(0x4e2d)) + QStringLiteral("\n末行");
    const QString path = dir.filePath(QStringLiteral("一百节点.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    QVERIFY(std::holds_alternative<Project>(FileService::load(path)));
    MainWindow window;
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(window.openFile(path));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    const auto before = canvasNodes(view);
    QCOMPARE(before.size(), 100);
    int contentItems = 0;
    for (auto *item : view->scene()->items())
        if (!item->parentItem())
            ++contentItems;
    // 100个主题和99条树线；快捷加号及其文字属于主题子图元，不混入内容计数。
    QCOMPARE(contentItems, 199);
    const auto values = before.values();
    QMap<ID, QPointF> positions;
    QMap<ID, QRectF> bounds;
    QMap<ID, QString> titles;
    for (auto it = before.constBegin(); it != before.constEnd(); ++it)
    {
        positions.insert(it.key(), it.value()->pos());
        bounds.insert(it.key(), it.value()->boundingRect());
        titles.insert(it.key(), it.value()->toolTip());
    }
    for (int i = 0; i < values.size(); ++i)
    {
        QVERIFY(qIsFinite(values.at(i)->pos().x()));
        QVERIFY(qIsFinite(values.at(i)->pos().y()));
        for (int j = i + 1; j < values.size(); ++j)
            QVERIFY2(
                !values.at(i)->sceneBoundingRect().intersects(values.at(j)->sceneBoundingRect()),
                qPrintable(values.at(i)->nodeId() + QStringLiteral(" 与 ") +
                           values.at(j)->nodeId()));
    }
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *document = window.findChild<ProjectDocument *>();
    const qint64 revision = document->sessionRevision();
    outline->setCurrentItem(outline->topLevelItem(0)->child(8)->child(9));
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    const auto after =
        canvasNodes(reopened.findChild<QGraphicsView *>(QStringLiteral("topicPreview")));
    QCOMPARE(after.size(), 100);
    for (auto it = positions.constBegin(); it != positions.constEnd(); ++it)
    {
        QCOMPARE(after.value(it.key())->pos(), it.value());
        QCOMPARE(after.value(it.key())->boundingRect(), bounds.value(it.key()));
        QCOMPARE(after.value(it.key())->toolTip(), titles.value(it.key()));
    }
}

void TstUi::treeCanvasCollapsedSelectionIsViewOnly()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Project project = canvasProject();
    auto &sheet = std::get<TreeSheet>(project.sheets.first());
    sheet.nodes[canvasId(QStringLiteral("branch-0"))].collapsed = true;
    const QString path = dir.filePath(QStringLiteral("折叠定位.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    QVERIFY(std::holds_alternative<Project>(FileService::load(path)));
    MainWindow window;
    QVERIFY(window.openFile(path));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *document = window.findChild<ProjectDocument *>();
    QCOMPARE(canvasNodes(view).size(), 5);
    const qint64 revision = document->sessionRevision();
    outline->setCurrentItem(outline->topLevelItem(0)->child(0)->child(0));
    QCOMPARE(canvasNodes(view).size(), 7);
    QVERIFY(std::get<TreeSheet>(document->project().sheets.first())
                .nodes.value(canvasId(QStringLiteral("branch-0")))
                .collapsed);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!document->isModified());
    QVERIFY(window.saveProjectTo(path));
    QVERIFY(window.openFile(path));
    QCOMPARE(canvasNodes(view).size(), 5);
}

void TstUi::multilineTitleInputMethodAndCancel()
{
    MainWindow window;
    const QString original = window.currentRootTitle();
    window.findChild<QAction *>(QStringLiteral("renameTopic"))->trigger();
    auto *editor = window.findChild<QPlainTextEdit *>(QStringLiteral("canvasTitleEditor"));
    QVERIFY(editor);
    QVERIFY(editor->textCursor().hasSelection());
    editor->setPlainText(QStringLiteral("首行"));
    editor->moveCursor(QTextCursor::End);
    QTest::keyClick(editor, Qt::Key_Return, Qt::ShiftModifier);
    editor->insertPlainText(QStringLiteral("次行"));
    QInputMethodEvent preedit(QStringLiteral("zhong"), {});
    QCoreApplication::sendEvent(editor, &preedit);
    QTest::keyClick(editor, Qt::Key_Return);
    QCOMPARE(window.currentRootTitle(), original);
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("中"));
    QCoreApplication::sendEvent(editor, &commit);
    QTest::keyClick(editor, Qt::Key_Return);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("首行\n次行中"));
    auto *document = window.findChild<ProjectDocument *>();
    const qint64 revision = document->sessionRevision();
    window.findChild<QAction *>(QStringLiteral("renameTopic"))->trigger();
    answerCanvasTitle(window, QStringLiteral("取消多行\n不应写入"), false);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("首行\n次行中"));
}

void TstUi::siblingKeyboardInsertionRoundTrip()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    QTest::keyClick(outline, Qt::Key_Return); // 根Enter新增子主题
    answerCanvasTitle(window, QStringLiteral("首个分支"));
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("首个分支"));
    const ID parent = outline->currentItem()->parent()->data(0, Qt::UserRole).toString();
    QTest::keyClick(outline, Qt::Key_Return);
    answerCanvasTitle(window, QStringLiteral("第二个分支"));
    QCOMPARE(outline->currentItem()->text(0), QStringLiteral("第二个分支"));
    QCOMPARE(outline->currentItem()->parent()->data(0, Qt::UserRole).toString(), parent);
    outline->setCurrentItem(outline->topLevelItem(0)->child(0));
    window.findChild<QAction *>(QStringLiteral("addSiblingTopic"))->trigger();
    answerCanvasTitle(window, QStringLiteral("插入中间"));
    QCOMPARE(outline->topLevelItem(0)->childCount(), 3);
    QCOMPARE(outline->topLevelItem(0)->child(1)->text(0), QStringLiteral("插入中间"));
    QCOMPARE(outline->topLevelItem(0)->child(2)->text(0), QStringLiteral("第二个分支"));
    auto *commands = window.findChild<CommandService *>();
    commands->undo();
    QCOMPARE(outline->topLevelItem(0)->childCount(), 2);
    commands->redo();
    QCOMPARE(outline->topLevelItem(0)->childCount(), 3);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("同级编辑.lingya"));
    QVERIFY(window.saveProjectTo(path));
    QVERIFY(window.openFile(path));
    QCOMPARE(outline->topLevelItem(0)->child(1)->text(0), QStringLiteral("插入中间"));
}

void TstUi::deletionCancelAndRootProtection()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *remove = window.findChild<QAction *>(QStringLiteral("deleteTopic"));
    QVERIFY(!remove->isEnabled());
    const qint64 rootRevision = document->sessionRevision();
    QTest::keyClick(outline, Qt::Key_Delete);
    QCOMPARE(document->sessionRevision(), rootRevision);
    QVERIFY(!commands->canUndo());
    window.findChild<QAction *>(QStringLiteral("addChildTopic"))->trigger();
    answerCanvasTitle(window, QStringLiteral("取消删除的主题"));
    QVERIFY(remove->isEnabled());
    const qint64 revision = document->sessionRevision();
    const ID selected = outline->currentItem()->data(0, Qt::UserRole).toString();
    answerDeletion(QStringLiteral("取消"));
    QTest::keyClick(outline, Qt::Key_Delete);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), selected);
    QCOMPARE(outline->topLevelItem(0)->childCount(), 1);
    QTimer::singleShot(0,
                       []
                       {
                           for (QWidget *top : QApplication::topLevelWidgets())
                               if (auto *box = qobject_cast<QMessageBox *>(top))
                                   QTest::keyClick(box, Qt::Key_Return);
                       });
    remove->trigger(); // 默认按钮是取消，Enter也不能误删
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(outline->topLevelItem(0)->childCount(), 1);
}

void TstUi::deletionPoliciesAndUndo_data()
{
    QTest::addColumn<bool>("deleteTasks");
    QTest::newRow("保留独立任务") << false;
    QTest::newRow("连同任务删除") << true;
}

void TstUi::deletionPoliciesAndUndo()
{
    QFETCH(bool, deleteTasks);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const Project fixture = deletionProject();
    const QString path = dir.filePath(QStringLiteral("删除影响.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, fixture)));
    QVERIFY(std::holds_alternative<Project>(FileService::load(path)));
    MainWindow window;
    QVERIFY(window.openFile(path));
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    const Project original = document->snapshot();
    outline->setCurrentItem(outline->topLevelItem(0)->child(1));
    QString impact;
    answerDeletion(deleteTasks ? QStringLiteral("连同任务一起删除")
                               : QStringLiteral("保留任务并删除主题"),
                   &impact);
    window.findChild<QAction *>(QStringLiteral("deleteTopic"))->trigger();
    QVERIFY(impact.contains(QStringLiteral("共2个主题")));
    QVERIFY(impact.contains(QStringLiteral("关联任务1项")));
    const auto &tree = std::get<TreeSheet>(document->project().sheets.first());
    QCOMPARE(tree.nodes.size(), 5);
    QVERIFY(!tree.nodes.contains(canvasId(QStringLiteral("branch-1"))));
    QVERIFY(tree.relations.isEmpty() && tree.annotations.isEmpty() && tree.comments.isEmpty());
    QCOMPARE(document->project().cards.first().sourceState, QStringLiteral("missing"));
    QCOMPARE(document->project().routes.size(), 1);
    QCOMPARE(document->project().drafts.size(), 1);
    QCOMPARE(outline->currentItem(), outline->topLevelItem(0));
    QCOMPARE(document->project().tasks.size(), deleteTasks ? 1 : 2);
    if (deleteTasks)
        QVERIFY(document->project().tasks.first().predecessorIds.isEmpty());
    else
        QVERIFY(!document->project().tasks.first().source.has_value());
    // 删除中间分支后，存活兄弟的order仍必须连续。
    QCOMPARE(tree.nodes.value(canvasId(QStringLiteral("branch-2"))).order, 1);
    QVERIFY(window.saveProjectTo(path));
    QVERIFY(std::holds_alternative<Project>(FileService::load(path)));
    commands->undo();
    QVERIFY(!commands->canUndo()); // 删除作为唯一的一次事务
    auto beforeJson = ProjectJson::toJson(original);
    auto afterJson = ProjectJson::toJson(document->project());
    for (const QString &key : {QStringLiteral("revision"), QStringLiteral("updatedAt")})
    {
        beforeJson.remove(key);
        afterJson.remove(key);
    }
    QCOMPARE(afterJson, beforeJson);
    commands->redo();
    QCOMPARE(std::get<TreeSheet>(document->project().sheets.first()).nodes.size(), 5);
}

void TstUi::exportManualFixtures()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString output = qEnvironmentVariable("LINGYA_MANUAL_FIXTURES", temporary.path());
    QVERIFY(QDir().mkpath(output));
    Project hundred = canvasProject(9, 10);
    auto &large = std::get<TreeSheet>(hundred.sheets.first());
    large.nodes[canvasId(QStringLiteral("leaf-0-0"))].title =
        QString(120, QChar(0x4e2d)) + QStringLiteral("\n末行");
    Project collapsed = canvasProject();
    std::get<TreeSheet>(collapsed.sheets.first())
        .nodes[canvasId(QStringLiteral("branch-0"))]
        .collapsed = true;
    Project flowSample = ProjectFactory::createFlowchart(QStringLiteral("分支与回路样例"));
    auto &flowSheet = std::get<FlowSheet>(flowSample.sheets.first());
    const ID startId = flowSheet.nodes.firstKey();
    FlowNode decision;
    decision.id = canvasId("sample-decision");
    decision.role = "decision";
    decision.title = QStringLiteral("验收通过？");
    decision.position = {0, 180};
    flowSheet.nodes.insert(decision.id, decision);
    FlowNode end;
    end.id = canvasId("sample-end");
    end.role = "end";
    end.title = QStringLiteral("完成");
    end.position = {300, 400};
    flowSheet.nodes.insert(end.id, end);
    const QVector<QPair<ID, ID>> endpoints{
        {startId, decision.id}, {decision.id, end.id}, {decision.id, startId}};
    for (int i = 0; i < endpoints.size(); ++i)
    {
        FlowEdge edge;
        edge.id = canvasId(QStringLiteral("sample-edge-%1").arg(i));
        edge.sourceId = endpoints.at(i).first;
        edge.targetId = endpoints.at(i).second;
        edge.style = flowSheet.defaultEdgeStyle;
        edge.label = i == 0   ? QStringLiteral("检查")
                     : i == 1 ? QStringLiteral("是")
                              : QStringLiteral("否，重试");
        flowSheet.edges.append(edge);
    }
    Project offline = canvasProject(3, 1);
    const auto &offlineTree = std::get<TreeSheet>(offline.sheets.first());
    Task task;
    task.id = canvasId("sample-task");
    task.title = offlineTree.nodes.value(canvasId("branch-0")).title;
    task.source = TaskSource{offlineTree.id, canvasId("branch-0")};
    task.progress = 40;
    task.startDate = QDate(2026, 10, 31);
    task.endDate = QDate(2026, 11, 2);
    offline.tasks.append(task);
    const auto card = ReviewService::createCard(offline, offlineTree.id, canvasId("branch-0"));
    QVERIFY(card.has_value());
    offline.cards.append(*card);
    const QVector<QPair<QString, Project>> samples = {
        {QStringLiteral("01-basic.lingya"), canvasProject()},
        {QStringLiteral("02-delete-impact.lingya"), deletionProject()},
        {QStringLiteral("03-hundred-nodes.lingya"), hundred},
        {QStringLiteral("04-collapsed.lingya"), collapsed},
        {QStringLiteral("05-flow.lingya"), flowSample},
        {QStringLiteral("06-offline.lingya"), offline}};
    for (const auto &sample : samples)
    {
        const QString path = QDir(output).filePath(sample.first);
        QVERIFY(!QFile::exists(path)); // 受控样例只新建，不覆盖用户文件
        QVERIFY(std::holds_alternative<qint64>(FileService::save(path, sample.second)));
        const auto reloaded = FileService::load(path);
        QVERIFY(std::holds_alternative<Project>(reloaded));
        QCOMPARE(ProjectJson::toJson(std::get<Project>(reloaded)),
                 ProjectJson::toJson(sample.second));
    }
}

void TstUi::unsavedPromptButtonsAreChineseAndCancelKeepsContent()
{
    MainWindow window;
    QVERIFY(window.renameRootTo(QStringLiteral("必须保留的内容")));
    bool chinese = false;
    QTimer::singleShot(
        0,
        [&]
        {
            for (QWidget *top : QApplication::topLevelWidgets())
            {
                if (auto *box = qobject_cast<QMessageBox *>(top))
                {
                    chinese =
                        box->button(QMessageBox::Save)->text() == QStringLiteral("保存") &&
                        box->button(QMessageBox::Discard)->text() == QStringLiteral("放弃修改") &&
                        box->button(QMessageBox::Cancel)->text() == QStringLiteral("取消");
                    box->button(QMessageBox::Cancel)->click();
                }
            }
        });
    // 新建工程与新建工作表是不同入口，用稳定对象名避免误开工作表窗口。
    QAction *create = window.findChild<QAction *>(QStringLiteral("newProject"));
    QVERIFY(create != nullptr);
    create->trigger();
    QVERIFY(chinese);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("必须保留的内容"));
    QVERIFY(window.findChild<ProjectDocument *>()->isModified());
}

void TstUi::topRightAccountShowsPreview_data()
{
    QTest::addColumn<int>("width");
    QTest::newRow("wide") << 1536;
    QTest::newRow("narrow-with-local-account") << 800;
}

void TstUi::topRightAccountShowsPreview()
{
    QFETCH(int, width);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setSessionRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setSessionRootForTest(m_sessionDir.path()); });
    auth_test::Network network;
    auto *auth = new OnlineAuthService(root.path(), nullptr, &network,
                                       std::make_unique<SessionSecretStore>());
    MainWindow window(nullptr, auth);
    window.setStyleSheet(AppearanceService::styleSheet("mint"));
    const bool local = width == 800;
    if (local)
    {
        QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
            root.path(), QStringLiteral("本机测试账号"), QStringLiteral("test123"))));
        QVERIFY(window.loginSession(QStringLiteral("本机测试账号"), QStringLiteral("test123")));
    }
    QVERIFY(window.renameRootTo(QStringLiteral("编辑内容保留在本机")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto revision = document->sessionRevision();
    const auto projectId = window.currentProjectId();
    window.resize(width, 820);
    window.showHomePage();
    window.show();
    const auto captures = qEnvironmentVariable("LINGYA_ACCOUNT_CORNER_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    auto *menu = window.menuBar();
    auto *corner = qobject_cast<QToolButton *>(menu->cornerWidget(Qt::TopRightCorner));
    QVERIFY(corner && !corner->icon().isNull());
    for (bool home : {true, false})
    {
        if (!home)
            window.findChild<QPushButton *>("homeContinue")->click();
        QCoreApplication::processEvents();
        QCOMPARE(window.findChild<QWidget *>("homePage")->isVisible(), home);
        QVERIFY(corner->isVisible() && corner->isEnabled());
        QCOMPARE(corner->text(), QStringLiteral("登录"));
        QCOMPARE(corner->accessibleName(), corner->text());
        QVERIFY(menu->rect().contains(corner->geometry()));
        QVERIFY(menu->width() - corner->geometry().right() < 32);
        for (auto *action : menu->actions())
            QVERIFY(!corner->geometry().intersects(menu->actionGeometry(action)));
        if (!captures.isEmpty() && home)
            QVERIFY(window.grab().save(captures + QStringLiteral("/首页右上角-%1.png").arg(width)));

        bool opened = false;
        QTimer::singleShot(
            0, &window,
            [&]
            {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto close = qScopeGuard([dialog] { dialog->reject(); });
                QCOMPARE(dialog->objectName(), QStringLiteral("onlineAccountDialog"));
                auto *tabs = dialog->findChild<QTabWidget *>("onlineAuthTabs");
                auto *status = dialog->findChild<QLabel *>("onlineAuthStatus");
                QVERIFY(tabs && status && status->isVisible());
                QVERIFY(status->text().contains(QStringLiteral("账号服务待接入")));
                QVERIFY(!dialog->findChild<QLineEdit *>("onlineProjectUrl"));
                QCOMPARE(tabs->currentIndex(), 0);
                QCOMPARE(tabs->count(), 3);
                auto *email = dialog->findChild<QLineEdit *>("onlineLoginEmail");
                QVERIFY(email && email->isReadOnly());
                QTest::keyClicks(email, "test@example.com");
                QVERIFY(email->text().isEmpty());
                const QStringList pages{QStringLiteral("登录"), QStringLiteral("注册"),
                                        QStringLiteral("找回密码")};
                const QStringList submits{"onlineLogin", "onlineConfirm", "onlineReset"};
                for (int i = 0; i < pages.size(); ++i)
                {
                    QTest::mouseClick(tabs->tabBar(), Qt::LeftButton, Qt::NoModifier,
                                      tabs->tabBar()->tabRect(i).center());
                    QCOMPARE(tabs->currentIndex(), i);
                    QCOMPARE(tabs->tabText(i), pages.at(i));
                    auto *scroll = qobject_cast<QScrollArea *>(tabs->currentWidget());
                    auto *submit = dialog->findChild<QPushButton *>(submits.at(i));
                    QVERIFY(scroll && submit && !submit->isEnabled());
                    QCoreApplication::processEvents();
                    if (dialog->height() < 540 || dialog->width() < 480)
                        scroll->ensureWidgetVisible(submit);
                    const QRect actionBounds(submit->mapTo(scroll->viewport(), QPoint()),
                                             submit->size());
                    QVERIFY(scroll->viewport()->rect().contains(actionBounds));
                    if (!captures.isEmpty() && home && width == 1536)
                    {
                        QCoreApplication::processEvents();
                        QVERIFY(dialog->grab().save(captures + QLatin1Char('/') + pages.at(i) +
                                                    QStringLiteral("预览.png")));
                    }
                }
                opened = true;
            });
        QTest::mouseClick(corner, Qt::LeftButton);
        QVERIFY(opened);
    }
    QCOMPARE(network.sent.size(), 0);
    QVERIFY(!auth->loggedIn());
    QCOMPARE(window.isLoggedIn(), local);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(window.currentProjectId(), projectId);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("编辑内容保留在本机"));
}

void TstUi::cloudWorkspaceSavesAndExports()
{
    QTemporaryDir root, target;
    QVERIFY(root.isValid() && target.isValid());
    auto owner = std::make_unique<SyncStore>(root.filePath("sync"));
    QVERIFY(owner->open());
    MainWindow::setSessionRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setSessionRootForTest(m_sessionDir.path()); });
    auth_test::Network network, cloud;
    auto *auth = new OnlineAuthService(root.path(), nullptr, &network,
                                       std::make_unique<SessionSecretStore>());
    QVERIFY(auth->configure(
        {"https://abcdefghijklmnopqrst.supabase.co", "sb_publishable_offline_test_only_123456"},
        false));
    MainWindow window(nullptr, auth, &cloud);
    auto *sync = window.findChild<SyncService *>();
    auto *document = window.findChild<ProjectDocument *>();
    auto *timer = window.findChild<QTimer *>("cloudAutoSave");
    QVERIFY(document && timer && sync && sync->configure("https://example.test"));
    QVERIFY(sync->configure(""));
    QCoreApplication::processEvents();
    network.replies << auth_test::good();
    auth->login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync->session());
    window.findChild<QAction *>("newProject")->trigger();
    QVERIFY(document->isModified());
    owner.reset();
    window.findChild<QAction *>("saveProject")->trigger();
    QCOMPARE(sync->pendingCloudKeys().size(), 1);
    const auto key = sync->pendingCloudKeys().first();
    const auto first = sync->pendingContent(key);
    QVERIFY(!first.isEmpty());
    QVERIFY(!document->isModified());
    timer->setInterval(20);
    QVERIFY(window.renameRootTo(QStringLiteral("自动上传")));
    QTRY_VERIFY(!document->isModified());
    QVERIFY(sync->pendingContent(key) != first);
    QCOMPARE(sync->pendingContent(key), ProjectJson::toBytes(document->project()));
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("已保存到云端")));
    const auto exported = target.filePath("copy.lingya");
    QVERIFY(window.exportProjectTo(exported));
    const auto saved = FileService::load(exported);
    QVERIFY(std::holds_alternative<Project>(saved));
    QVERIFY(!sync->binding(exported, {}));
    QVERIFY(window.renameRootTo(QStringLiteral("只更新云端")));
    window.findChild<QAction *>("saveProject")->trigger();
    QCOMPARE(sync->pendingCloudKeys(), QStringList{key});
    QCOMPARE(sync->pendingContent(key), ProjectJson::toBytes(document->project()));
    QCOMPARE(ProjectJson::toBytes(std::get<Project>(FileService::load(exported))),
             ProjectJson::toBytes(std::get<Project>(saved)));
    QDirIterator files(root.path(), {"*.lingya"}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(!files.hasNext());
    const auto pending = ProjectJson::toBytes(document->project());
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QInputDialog *>();
                           QVERIFY(dialog);
                           dialog->accept();
                       });
    window.findChild<QAction *>("pendingCloudProjects")->trigger();
    QCOMPARE(ProjectJson::toBytes(document->project()), pending);
    QCOMPARE(sync->pendingCloudKeys().size(), 1);
    bool inspected = false;
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("onlineAccountDialog");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard([dialog] { dialog->reject(); });
                           QVERIFY(dialog->findChild<QLabel *>("onlineAccountEmail"));
                           for (auto *label : dialog->findChildren<QLabel *>())
                           {
                               QVERIFY(!label->text().contains(auth->localUserId()));
                               QVERIFY(!label->text().contains(QStringLiteral("本机文件区")));
                               QVERIFY(!label->text().contains(root.path()));
                           }
                           const auto dir = qEnvironmentVariable("LINGYA_CLOUD_CAPTURE_DIR");
                           if (!dir.isEmpty())
                               QVERIFY(dialog->grab().save(dir + "/账号概览.png"));
                           inspected = true;
                       });
    window.findChild<QAction *>("onlineAccount")->trigger();
    QVERIFY(inspected);
    window.findChild<QAction *>("saveCloudCopy")->trigger();
    QCOMPARE(sync->pendingCloudKeys().size(), 2);
    auto *home = window.findChild<HomePage *>();
    QVERIFY(home);
    for (const auto *kind : {"fishbone", "flowchart", "gantt", "mindmap"})
    {
        window.showHomePage();
        const auto before = sync->pendingCloudKeys();
        home->templateRequested(QString::fromLatin1(kind));
        const auto after = sync->pendingCloudKeys();
        QCOMPARE(after.size(), before.size() + 1);
        QVERIFY(!before.contains(after.first()));
        QCOMPARE(sync->pendingContent(after.first()), ProjectJson::toBytes(document->project()));
        QVERIFY(!document->isModified());
    }
    QDirIterator templates(root.path(), {"*.lingya"}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(!templates.hasNext());
    const auto oldSpace = sync->cloudSpace();
    network.replies << auth_test::Reply{204, {}}
                    << auth_test::good(auth_test::session("22222222-3333-4444-5555-666666666666",
                                                          "next@example.com"));
    window.logoutSession();
    QTRY_VERIFY(!auth->busy());
    auth->login("next@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync->session());
    QVERIFY(sync->cloudSpace() != oldSpace);
    QVERIFY(window.renameRootTo(QStringLiteral("不能跨账号上传")));
    window.findChild<QAction *>("saveProject")->trigger();
    QVERIFY(document->isModified());
    QVERIFY(sync->pendingCloudKeys().isEmpty());
    QCOMPARE(cloud.sent.size(), 0);
}

void TstUi::cloudDownloadOpensWithoutLocalFile()
{
    QTemporaryDir root;
    MainWindow::setSessionRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setSessionRootForTest(m_sessionDir.path()); });
    auth_test::Network network, cloud;
    auto *auth = new OnlineAuthService(root.path(), nullptr, &network,
                                       std::make_unique<SessionSecretStore>());
    QVERIFY(auth->configure(
        {"https://abcdefghijklmnopqrst.supabase.co", "sb_publishable_offline_test_only_123456"},
        false));
    MainWindow window(nullptr, auth, &cloud);
    auto *sync = window.findChild<SyncService *>();
    QVERIFY(sync && sync->configure("https://example.test"));
    QCoreApplication::processEvents();
    network.replies << auth_test::good();
    auth->login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync->session());
    const auto project = ProjectFactory::createMindmap(QStringLiteral("云端课程计划"));
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray tag = "\"12345678-1234-1234-1234-123456789123\"";
    const auto bytes = ProjectJson::toBytes(project);
    QJsonObject item{{"id", id}, {"head_revision", 2}, {"title", project.title}};
    auth_test::Reply download{200, bytes};
    download.headers = {
        {"X-Content-SHA256", SyncStore::digest(bytes)}, {"ETag", tag}, {"X-Lingya-Revision", "2"}};
    cloud.replies
        << auth_test::Reply{200, QJsonDocument(QJsonObject{{"items", QJsonArray{item}}}).toJson()}
        << download;
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("cloudProjects");
                           QVERIFY(dialog);
                           QTimer::singleShot(8000, dialog, &QDialog::reject);
                           auto *open = dialog->findChild<QPushButton *>("cloudOpen");
                           QTRY_VERIFY(open && open->isEnabled());
                           const auto dir = qEnvironmentVariable("LINGYA_CLOUD_CAPTURE_DIR");
                           if (!dir.isEmpty())
                               QVERIFY(dialog->grab().save(dir + "/云端工程.png"));
                           open->click();
                       });
    window.findChild<QAction *>("openProject")->trigger();
    QCOMPARE(window.currentProjectId(), project.id);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("已保存到云端")));
    QVERIFY(window.renameRootTo(QStringLiteral("续写同一个云端工程")));
    auth_test::Reply uploaded{200, "{}"};
    uploaded.headers = {{"ETag", "\"23456789-2345-2345-2345-234567891234\""},
                        {"X-Lingya-Revision", "3"}};
    cloud.replies << uploaded;
    window.findChild<QAction *>("saveProject")->trigger();
    QTRY_COMPARE(cloud.sent.size(), 3);
    QCOMPARE(cloud.sent.last().request.rawHeader("If-Match"), tag);
    QVERIFY(cloud.sent.last().request.url().path().endsWith(id));
    QTRY_VERIFY(sync->pendingCloudKeys().isEmpty());
    QDirIterator files(root.path(), {"*.lingya"}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(!files.hasNext());
}

void TstUi::cloudRefreshKeepsExactSelection()
{
    QTemporaryDir root;
    MainWindow::setSessionRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setSessionRootForTest(m_sessionDir.path()); });
    auth_test::Network network, cloud;
    auto *auth = new OnlineAuthService(root.path(), nullptr, &network,
                                       std::make_unique<SessionSecretStore>());
    QVERIFY(auth->configure(
        {"https://abcdefghijklmnopqrst.supabase.co", "sb_publishable_offline_test_only_123456"},
        false));
    MainWindow window(nullptr, auth, &cloud);
    auto *sync = window.findChild<SyncService *>();
    QVERIFY(sync && sync->configure("https://example.test"));
    QCoreApplication::processEvents();
    network.replies << auth_test::good();
    auth->login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync->session());
    const auto page = [](const QJsonArray &items)
    { return auth_test::Reply{200, QJsonDocument(QJsonObject{{"items", items}}).toJson()}; };
    const auto project = [](const QString &name)
    {
        return QJsonObject{{"title", name},
                           {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                           {"head_revision", 3},
                           {"etag", "test"}};
    };
    const auto a = project("A"), b = project("B");
    const QJsonObject v1{{"revision", 1}}, v2{{"revision", 2}}, v3{{"revision", 3}};
    cloud.replies << page({a, b}) << page({b, a}) << page({v2, v1}) << page({v3, v2, v1})
                  << page({v3, v2});
    bool finished = false;
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("cloudProjects");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard([dialog] { dialog->reject(); });
                           auto *rows = dialog->findChild<QListWidget *>("cloudProjectList");
                           auto *history = dialog->findChild<QPushButton *>("cloudHistory");
                           auto *refresh = dialog->findChild<QPushButton *>("cloudRefresh");
                           auto *restore = dialog->findChild<QPushButton *>("cloudRestore");
                           QVERIFY(rows && history && refresh && restore);
                           QTRY_COMPARE(rows->count(), 2);
                           rows->setCurrentRow(1);
                           refresh->click();
                           QTRY_VERIFY(refresh->isEnabled());
                           QCOMPARE(rows->currentRow(), 0);
                           QVERIFY(rows->currentItem()->text().startsWith("B"));
                           history->click();
                           QTRY_COMPARE(rows->count(), 2);
                           rows->setCurrentRow(1);
                           refresh->click();
                           QTRY_COMPARE(rows->count(), 3);
                           QCOMPARE(rows->currentRow(), 2);
                           QVERIFY(restore->isEnabled());
                           refresh->click();
                           QTRY_COMPARE(rows->count(), 2);
                           QCOMPARE(rows->currentRow(), -1);
                           QVERIFY(!restore->isEnabled());
                           finished = true;
                       });
    window.findChild<QAction *>("openProject")->trigger();
    QVERIFY(finished);
    QCOMPARE(cloud.sent.size(), 5);
}

void TstUi::onlineIdentityKeepsLocalDocumentAndHistory()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setSessionRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setSessionRootForTest(m_sessionDir.path()); });
    auth_test::Network network;
    auto *auth = new OnlineAuthService(root.path(), nullptr, &network,
                                       std::make_unique<SessionSecretStore>());
    QVERIFY(auth->configure(
        {"https://abcdefghijklmnopqrst.supabase.co", "sb_publishable_offline_test_only_123456"},
        false));
    MainWindow window(nullptr, auth);
    QCoreApplication::processEvents();
    QVERIFY(window.renameRootTo(QStringLiteral("只保存在本机的内容")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto revision = document->sessionRevision();
    const auto projectId = window.currentProjectId();
    auto *undo = window.findChild<QAction *>("undoEdit");
    QVERIFY(undo && undo->isEnabled());
    auto *corner = window.findChild<QToolButton *>("accountCornerButton");
    QVERIFY(corner);
    QCOMPARE(corner->text(), QStringLiteral("登录"));
    network.replies << auth_test::good();
    auth->login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(window.isLoggedIn());
    QCOMPARE(corner->text(), QStringLiteral("我的账号"));
    QCOMPARE(window.sessionUserName(), QString("reader@example.com"));
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(window.currentProjectId(), projectId);
    QVERIFY(document->isModified());
    QVERIFY(undo->isEnabled());
    QVERIFY(!window.saveProjectToOwned(QStringLiteral("联网账号的本地作品")));
    const auto saved = root.filePath(QStringLiteral("主动导出.lingya"));
    QVERIFY(window.exportProjectTo(saved));
    QVERIFY(QFile::exists(saved));
    QVERIFY(!QFile::exists(root.filePath("accounts.json")));
    network.replies << auth_test::Reply{204, {}};
    window.logoutSession();
    QTRY_VERIFY(!auth->busy());
    QVERIFY(!window.isLoggedIn());
    QCOMPARE(corner->text(), QStringLiteral("登录"));
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("只保存在本机的内容"));
    QVERIFY(QFile::exists(saved));
    undo->trigger();
    QVERIFY(window.currentRootTitle() != QStringLiteral("只保存在本机的内容"));
    for (const auto &call : network.sent)
    {
        QVERIFY(!call.body.contains("project"));
        QVERIFY(!call.body.contains("sheets"));
        QVERIFY(!QJsonDocument(call.body).toJson().contains(
            QStringLiteral("只保存在本机的内容").toUtf8()));
    }
}

void TstUi::loggedInSaveNamesIntoOwnedFolderOnly()
{
    QTemporaryDir sessionRoot;
    QVERIFY(sessionRoot.isValid());
    MainWindow::setSessionRootForTest(sessionRoot.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        sessionRoot.path(), QStringLiteral("测试用户"), QStringLiteral("abc123"))));

    MainWindow w;
    QVERIFY(w.loginSession(QStringLiteral("测试用户"), QStringLiteral("abc123")));
    QVERIFY(w.isLoggedIn());
    QVERIFY(w.renameRootTo(QStringLiteral("登录态保存内容")));
    QVERIFY(w.saveProjectToOwned(QStringLiteral(" 我的工程 ")));   // 命名去空白

    const QString ownedPath = UserFileService::userDir(sessionRoot.path(), QStringLiteral("测试用户")) +
                              QStringLiteral("/我的工程.lingya");
    QVERIFY(QFile::exists(ownedPath));
    // 保存后状态干净（正式保存语义）
    QVERIFY(!w.windowTitle().contains(QLatin1Char('*')));

    // 同名再保存=原位覆盖（我的文件内的Ctrl+S不弹命名）
    QVERIFY(w.renameRootTo(QStringLiteral("第二版内容")));
    QVERIFY(w.saveProjectToOwned(QStringLiteral("我的工程")));
    MainWindow reader;
    QVERIFY(reader.openFile(ownedPath));
    QCOMPARE(reader.currentRootTitle(), QStringLiteral("第二版内容"));
}

void TstUi::loggedInOpenRejectsOthersButAllowsPublicAndOwn()
{
    QTemporaryDir sessionRoot;
    QVERIFY(sessionRoot.isValid());
    MainWindow::setSessionRootForTest(sessionRoot.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        sessionRoot.path(), QStringLiteral("甲同学"), QStringLiteral("abc123"))));

    // 其他用户目录里放一个文件（直接经FileService落盘，模拟既有他人文件）
    const QString othersPath = UserFileService::userDir(sessionRoot.path(), QStringLiteral("乙同学")) +
                               QStringLiteral("/她的工程.lingya");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(
        othersPath, ProjectFactory::createMindmap(QStringLiteral("乙的内容")))));

    MainWindow w;
    QVERIFY(w.loginSession(QStringLiteral("甲同学"), QStringLiteral("abc123")));
    QVERIFY(w.renameRootTo(QStringLiteral("甲的当前内容")));

    // 他人的文件：拒绝打开，当前工程保持
    autoCloseMessageBoxes();
    QVERIFY(!w.openFile(othersPath));
    QCOMPARE(w.currentRootTitle(), QStringLiteral("甲的当前内容"));

    // 公有文件：照常打开
    QTemporaryDir publicDir;
    const QString publicPath = publicDir.filePath(QStringLiteral("公开工程.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(
        publicPath, ProjectFactory::createMindmap(QStringLiteral("公开内容")))));
    QVERIFY(w.openFile(publicPath));
    QCOMPARE(w.currentRootTitle(), QStringLiteral("中心主题"));   // 工厂默认根标题

    // 自己的文件：通过“我的文件”按名打开
    QVERIFY(w.saveProjectToOwned(QStringLiteral("甲的工程")));
    QVERIFY(w.openOwnedFile(QStringLiteral("甲的工程")));
}

void TstUi::loginSessionRejectsWrongPassword()
{
    QTemporaryDir sessionRoot;
    QVERIFY(sessionRoot.isValid());
    MainWindow::setSessionRootForTest(sessionRoot.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        sessionRoot.path(), QStringLiteral("丙同学"), QStringLiteral("abc123"))));

    MainWindow w;
    autoCloseMessageBoxes();   // 失败提示自动关闭
    QVERIFY(!w.loginSession(QStringLiteral("丙同学"), QStringLiteral("错误口令")));
    QVERIFY(!w.isLoggedIn());
}

void TstUi::loggedOutOpensAnyFileUnchanged()
{
    QTemporaryDir sessionRoot;
    QVERIFY(sessionRoot.isValid());
    MainWindow::setSessionRootForTest(sessionRoot.path());
    const QString othersPath = UserFileService::userDir(sessionRoot.path(), QStringLiteral("乙同学")) +
                               QStringLiteral("/她的工程.lingya");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(
        othersPath, ProjectFactory::createMindmap(QStringLiteral("乙的内容")))));

    MainWindow w;   // 未登录：现状不变，任何文件可开
    QVERIFY(w.openFile(othersPath));
    QVERIFY(!w.isLoggedIn());
}


void TstUi::loggedInOpensFileLooseInUsersRoot()
{
    // BUG-013复现：未登录把文件存进users根（不在任何用户子文件夹），登录后应能打开
    QTemporaryDir sessionRoot;
    QVERIFY(sessionRoot.isValid());
    MainWindow::setSessionRootForTest(sessionRoot.path());
    const QString loosePath = sessionRoot.filePath(QStringLiteral("users/散置工程.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(
        loosePath, ProjectFactory::createMindmap(QStringLiteral("散置内容")))));

    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        sessionRoot.path(), QStringLiteral("测试甲"), QStringLiteral("abc123"))));
    MainWindow w;
    QVERIFY(w.loginSession(QStringLiteral("测试甲"), QStringLiteral("abc123")));
    QVERIFY(w.openFile(loosePath)); // 修复前：被误判Others拒绝
}

void TstUi::ownedOpenCancelKeepsUnsavedProject()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setSessionRootForTest(root.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        root.path(), QStringLiteral("复核同学"), QStringLiteral("test-only-one"))));
    MainWindow window;
    QVERIFY(window.loginSession(QStringLiteral("复核同学"), QStringLiteral("test-only-one")));
    QVERIFY(window.saveProjectToOwned(QStringLiteral("已存工程")));
    QVERIFY(window.renameRootTo(QStringLiteral("不能丢的未保存修改")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    autoCloseMessageBoxes();
    QVERIFY(!window.openOwnedFile(QStringLiteral("已存工程")));
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(document->isModified());
}

void TstUi::ownedSaveProtectsExternalChanges_data()
{
    QTest::addColumn<bool>("removed");
    QTest::newRow("外部修改") << false;
    QTest::newRow("外部删除") << true;
}

void TstUi::ownedSaveProtectsExternalChanges()
{
    QFETCH(bool, removed);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setSessionRootForTest(root.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        root.path(), QStringLiteral("复核同学"), QStringLiteral("test-only-one"))));
    MainWindow window;
    QVERIFY(window.loginSession(QStringLiteral("复核同学"), QStringLiteral("test-only-one")));
    QVERIFY(window.saveProjectToOwned(QStringLiteral("防覆盖工程")));
    const QString path = UserFileService::userDir(root.path(), QStringLiteral("复核同学")) +
                         QStringLiteral("/防覆盖工程.lingya");
    QVERIFY(window.renameRootTo(QStringLiteral("当前未保存修改")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto before = ProjectJson::toJson(document->project());
    if (removed)
        QVERIFY(QFile::remove(path));
    else
        QVERIFY(std::holds_alternative<qint64>(
            FileService::save(path, ProjectFactory::createMindmap(QStringLiteral("外部版本")))));
    QByteArray externalBytes;
    if (!removed)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        externalBytes = file.readAll();
    }
    autoCloseMessageBoxes();
    QVERIFY(!window.saveProjectToOwned(QStringLiteral("防覆盖工程")));
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(document->isModified());
    if (removed)
        QVERIFY(!QFile::exists(path));
    else
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), externalBytes);
    }
}

void TstUi::ownedListUsesStableFileIdentity_data()
{
    QTest::addColumn<bool>("removed");
    QTest::newRow("排序变化") << false;
    QTest::newRow("所选文件删除") << true;
}

void TstUi::ownedListUsesStableFileIdentity()
{
    QFETCH(bool, removed);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString user = QStringLiteral("复核同学");
    const auto savedA =
        UserFileService::saveOwned(root.path(), user, QStringLiteral("原选中"),
                                   ProjectFactory::createMindmap(QStringLiteral("原选中")));
    const auto savedB =
        UserFileService::saveOwned(root.path(), user, QStringLiteral("旁边文件"),
                                   ProjectFactory::createMindmap(QStringLiteral("旁边文件")));
    QVERIFY(std::holds_alternative<QString>(savedA));
    QVERIFY(std::holds_alternative<QString>(savedB));
    QFile fileA(std::get<QString>(savedA));
    QFile fileB(std::get<QString>(savedB));
    QVERIFY(fileA.open(QIODevice::ReadWrite));
    QVERIFY(fileB.open(QIODevice::ReadWrite));
    QVERIFY(fileA.setFileTime(
        QDateTime::fromString(QStringLiteral("2025-01-02T00:00:00Z"), Qt::ISODate),
        QFileDevice::FileModificationTime));
    QVERIFY(fileB.setFileTime(
        QDateTime::fromString(QStringLiteral("2025-01-01T00:00:00Z"), Qt::ISODate),
        QFileDevice::FileModificationTime));
    fileA.close();
    fileB.close();
    UserFilesDialog dialog(root.path(), user);
    auto *list = dialog.findChild<QListWidget *>();
    QVERIFY(list && list->count() == 2);
    QVERIFY(list->item(0)->text().startsWith(QStringLiteral("原选中")));
    list->setCurrentRow(0);
    if (removed)
        QVERIFY(QFile::remove(fileA.fileName()));
    else
    {
        QVERIFY(fileB.open(QIODevice::ReadWrite));
        QVERIFY(fileB.setFileTime(
            QDateTime::fromString(QStringLiteral("2025-02-01T00:00:00Z"), Qt::ISODate),
            QFileDevice::FileModificationTime));
        fileB.close();
    }
    auto *open = findButton(dialog, QStringLiteral("打开"));
    QVERIFY(open);
    open->click();
    if (removed)
    {
        QVERIFY(dialog.selectedFileName().isEmpty());
        QVERIFY(dialog.result() != QDialog::Accepted);
        const auto labels = dialog.findChildren<QLabel *>();
        QVERIFY(std::any_of(labels.begin(), labels.end(),
                            [](const QLabel *label) { return !label->text().isEmpty(); }));
    }
    else
        QCOMPARE(dialog.selectedFileName(), QStringLiteral("原选中.lingya"));
}

void TstUi::loginDialogValidationRegistrationAndCancel()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    LoginDialog dialog(root.path());
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        dialog.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    const auto edits = dialog.findChildren<QLineEdit *>();
    QCOMPARE(edits.size(), 2);
    QLineEdit *name = nullptr;
    QLineEdit *password = nullptr;
    for (auto *edit : edits)
        if (edit->echoMode() == QLineEdit::Password)
            password = edit;
        else
            name = edit;
    QVERIFY(name && password);
    name->setText(QStringLiteral("对话框同学"));
    password->setText(QStringLiteral("test-only-one"));
    auto *login = findButton(dialog, QStringLiteral("登录"));
    auto *signup = findButton(dialog, QStringLiteral("注册并登录"));
    QVERIFY(login && signup);
    dialog.show();
    login->click();
    QVERIFY(dialog.result() != QDialog::Accepted);
    const auto labels = dialog.findChildren<QLabel *>();
    QVERIFY(std::any_of(labels.begin(), labels.end(), [](const QLabel *label)
                        { return label->text() == QStringLiteral("用户名或密码错误"); }));
    QCoreApplication::processEvents();
    QVERIFY(name->height() >= name->fontMetrics().height() + 12);
    QVERIFY(password->height() >= password->fontMetrics().height() + 12);
    const QString capture = qEnvironmentVariable("LINGYA_LOGIN_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(dialog.grab().save(capture));
    signup->click();
    QCOMPARE(dialog.result(), QDialog::Accepted);
    QCOMPARE(dialog.loggedInUserName(), QStringLiteral("对话框同学"));
    const QString accountPath = root.filePath(QStringLiteral("accounts.json"));
    QFile accounts(accountPath);
    QVERIFY(accounts.open(QIODevice::ReadOnly));
    const QByteArray before = accounts.readAll();
    accounts.close();
    LoginDialog cancelled(root.path());
    auto *cancel = findButton(cancelled, QStringLiteral("取消"));
    QVERIFY(cancel);
    cancelled.show();
    cancel->click();
    QVERIFY(cancelled.loggedInUserName().isEmpty());
    QVERIFY(accounts.open(QIODevice::ReadOnly));
    QCOMPARE(accounts.readAll(), before);
}

void TstUi::ownedListPreservesRepeatedExtension()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString user = QStringLiteral("复核同学");
    MainWindow::setSessionRootForTest(root.path());
    QVERIFY(std::holds_alternative<bool>(
        SessionService::createAccount(root.path(), user, QStringLiteral("test-only-one"))));
    QVERIFY(std::holds_alternative<QString>(UserFileService::saveOwned(
        root.path(), user, QStringLiteral("复验.lingya"),
        makeRecoveredProject(QStringLiteral("原文件"), QStringLiteral("原文件主题")))));
    QVERIFY(std::holds_alternative<QString>(UserFileService::saveOwned(
        root.path(), user, QStringLiteral("复验.lingya.lingya"),
        makeRecoveredProject(QStringLiteral("重复扩展"), QStringLiteral("应打开的主题")))));
    UserFilesDialog dialog(root.path(), user);
    auto *list = dialog.findChild<QListWidget *>();
    QVERIFY(list);
    bool found = false;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->text().startsWith(QStringLiteral("复验.lingya · ")))
        {
            list->setCurrentRow(i);
            found = true;
        }
    QVERIFY(found);
    auto *open = findButton(dialog, QStringLiteral("打开"));
    QVERIFY(open);
    open->click();
    QCOMPARE(dialog.selectedFileName(), QStringLiteral("复验.lingya.lingya"));
    const auto loaded = UserFileService::openOwned(root.path(), user, dialog.selectedFileName());
    QVERIFY(std::holds_alternative<Project>(loaded));
    const auto &sheet = std::get<TreeSheet>(std::get<Project>(loaded).sheets.first());
    QCOMPARE(sheet.nodes.value(sheet.rootId).title, QStringLiteral("应打开的主题"));
    MainWindow window;
    QVERIFY(window.loginSession(user, QStringLiteral("test-only-one")));
    QVERIFY(window.openOwnedFile(dialog.selectedFileName()));
    QVERIFY(window.renameRootTo(QStringLiteral("正确原位保存")));
    window.show();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    // 兼容旧文件名，只有明确选择该文件导出时才替换它。
    QVERIFY(window.exportProjectTo(
        QDir(UserFileService::userDir(root.path(), user)).filePath(dialog.selectedFileName())));
    QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<ProjectDocument *>()->isModified(), 2000);
    const auto original =
        UserFileService::openOwned(root.path(), user, QStringLiteral("复验.lingya"));
    const auto changed =
        UserFileService::openOwned(root.path(), user, QStringLiteral("复验.lingya.lingya"));
    QVERIFY(std::holds_alternative<Project>(original));
    QVERIFY(std::holds_alternative<Project>(changed));
    const auto &originalSheet = std::get<TreeSheet>(std::get<Project>(original).sheets.first());
    const auto &changedSheet = std::get<TreeSheet>(std::get<Project>(changed).sheets.first());
    QCOMPARE(originalSheet.nodes.value(originalSheet.rootId).title, QStringLiteral("原文件主题"));
    QCOMPARE(changedSheet.nodes.value(changedSheet.rootId).title, QStringLiteral("正确原位保存"));
}

void TstUi::ownedSaveRejectsEmptyNameForDotFile()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MainWindow::setSessionRootForTest(root.path());
    QVERIFY(std::holds_alternative<bool>(SessionService::createAccount(
        root.path(), QStringLiteral("复核同学"), QStringLiteral("test-only-one"))));
    MainWindow window;
    QVERIFY(window.loginSession(QStringLiteral("复核同学"), QStringLiteral("test-only-one")));
    QVERIFY(window.saveProjectToOwned(QStringLiteral(".lingya")));
    QVERIFY(window.renameRootTo(QStringLiteral("不应保存的修改")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto before = ProjectJson::toJson(document->project());
    autoCloseMessageBoxes();
    QVERIFY(!window.saveProjectToOwned(QString()));
    QVERIFY(document->isModified());
    QCOMPARE(ProjectJson::toJson(document->project()), before);
}

void TstUi::nodeStyleShapes_data()
{
    QTest::addColumn<QString>("shapeCode");
    for (const QString &code :
         {QStringLiteral("roundRect"), QStringLiteral("rect"), QStringLiteral("ellipse"),
          QStringLiteral("diamond"), QStringLiteral("parallelogram")})
        QTest::newRow(qPrintable(code)) << code;
}

void TstUi::nodeStyleShapes()
{
    QFETCH(QString, shapeCode);
    NodeStyle defaults;
    defaults.fill = QStringLiteral("#F0E0C0");
    defaults.color = QStringLiteral("#183A72");
    defaults.borderColor = QStringLiteral("#772244");
    defaults.fontSize = 24;
    defaults.bold = true;
    NodeStyleOverride local;
    local.shape = shapeCode;
    local.fontSize = 32;
    local.bold = false;
    local.borderWidth = 20;
    const NodeStyle resolved = NodeItem::resolvedStyle(defaults, local);
    QCOMPARE(resolved.fill, defaults.fill);
    QCOMPARE(resolved.fontSize, 32);
    QVERIFY(!resolved.bold);
    QFont fallback(QStringLiteral("Microsoft YaHei"));
    const QFont font = NodeItem::styledFont(fallback, resolved);
    QCOMPARE(font.pixelSize(), 32);
    QVERIFY(!font.bold());
    NodeItem item(QStringLiteral("长标题与图标共同显示\n样式Aa中文第二行"), font, nullptr,
                  QStringLiteral("star"), resolved);
    const QRectF text = item.textRect();
    for (const QPointF &corner :
         {text.topLeft(), text.topRight(), text.bottomLeft(), text.bottomRight()})
        QVERIFY(item.shape().contains(corner));
    QVERIFY(item.boundingRect().contains(item.shape().boundingRect().adjusted(-10, -10, 10, 10)));
    QImage image(item.boundingRect().size().toSize() + QSize(4, 4), QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.translate(-item.boundingRect().topLeft() + QPointF(2, 2));
    item.paint(&painter, nullptr, nullptr);
    painter.end();
    int fillPixels = 0, textPixels = 0, borderPixels = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
        {
            const QColor pixel = image.pixelColor(x, y);
            fillPixels += pixel == QColor(resolved.fill);
            textPixels += pixel == QColor(resolved.color);
            borderPixels += pixel == QColor(resolved.borderColor);
        }
    QVERIFY(fillPixels > 10 && textPixels > 0 && borderPixels > 0);
    const qreal expected =
        item.nodeRect().right() - (shapeCode == QStringLiteral("parallelogram") ? 12 : 0);
    QCOMPARE(item.horizontalAnchor(true), QPointF(expected, 0));
    QCOMPARE(item.horizontalAnchor(false), QPointF(-expected, 0));
    // 短中文标题按实际粗体宽度留余量，不能因小数像素取整把最后一个字挤到第二行。
    NodeStyle shortStyle = resolved;
    shortStyle.fontSize = 28;
    shortStyle.bold = true;
    const QFont shortFont = NodeItem::styledFont(fallback, shortStyle);
    const NodeItem shortItem(QStringLiteral("中心主题"), shortFont, nullptr, QString(), shortStyle);
    const QFontMetricsF metrics(shortFont);
    const QRectF singleLine = metrics.boundingRect(QRectF(0, 0, 10000, 10000),
                                                    Qt::AlignCenter | Qt::TextWrapAnywhere,
                                                    QStringLiteral("中心主题"));
    QVERIFY(shortItem.textRect().height() <= singleLine.height() + 0.01);
}

void TstUi::nodeStyleEditUndoAndRoundTrip()
{
    MainWindow window;
    if (!qEnvironmentVariableIsEmpty("LINGYA_STYLE_DIALOG_CAPTURE"))
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeStyle"));
    QVERIFY(document && commands && view && edit);
    const ID rootId = std::get<TreeSheet>(document->project().sheets.first()).rootId;
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changes(document, &ProjectDocument::changed);
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            chooseStyleColor(dialog, "styleFill", QStringLiteral("#E7F0FF"));
            chooseStyleColor(dialog, "styleColor", QStringLiteral("#102040"));
            chooseStyleColor(dialog, "styleBorderColor", QStringLiteral("#406080"));
            dialog->findChild<QLineEdit *>(QStringLiteral("styleFontFamily"))
                ->setText(QStringLiteral("Microsoft YaHei"));
            dialog->findChild<QLineEdit *>(QStringLiteral("styleBorderWidth"))
                ->setText(QStringLiteral("3.125"));
            auto *size = dialog->findChild<QComboBox *>(QStringLiteral("styleFontSize"));
            size->setCurrentIndex(size->findData(28));
            auto *bold = dialog->findChild<QComboBox *>(QStringLiteral("styleBold"));
            bold->setCurrentIndex(bold->findData(true));
            auto *shape = dialog->findChild<QComboBox *>(QStringLiteral("styleShape"));
            shape->setCurrentIndex(shape->findData(QStringLiteral("diamond")));
            const QString capture = qEnvironmentVariable("LINGYA_STYLE_DIALOG_CAPTURE");
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(capture));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(changes.count(), 1);
    QCOMPARE(document->sessionRevision(), revision + 1);
    const auto styled = ProjectJson::toJson(document->project());
    const auto local =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(rootId).style;
    QCOMPARE(local.fontSize.value(), 28);
    QCOMPARE(local.borderWidth.value(), 3.125);
    QCOMPARE(canvasNodes(view).value(rootId)->nodeStyle().shape, QStringLiteral("diamond"));
    const QRectF bounds = canvasNodes(view).value(rootId)->boundingRect();
    const QString canvasCapture = qEnvironmentVariable("LINGYA_STYLE_PREVIEW_CAPTURE");
    if (!canvasCapture.isEmpty())
    {
        window.show();
        window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
        QTest::qWait(20);
        QVERIFY(window.grab().save(canvasCapture));
    }
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(!commands->canUndo());
    commands->redo();
    QCOMPARE(ProjectJson::toJson(document->project()), styled);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("局部样式.lingya"));
    QVERIFY(window.saveProjectTo(file));
    MainWindow reopened;
    QVERIFY(reopened.openFile(file));
    auto *reopenedDocument = reopened.findChild<ProjectDocument *>();
    QCOMPARE(ProjectJson::toJson(reopenedDocument->project()), styled);
    auto *reopenedView = reopened.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QCOMPARE(canvasNodes(reopenedView).value(rootId)->boundingRect(), bounds);
    QCOMPARE(canvasNodes(reopenedView).value(rootId)->nodeStyle().fill, QStringLiteral("#E7F0FF"));
}

void TstUi::nodeStyleCancelInvalidResetAndNoOp()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeStyle"));
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.defaultNodeStyle.bold = true;
    tree.defaultNodeStyle.fontSize = 24;
    tree.defaultNodeStyle.fill = QStringLiteral("#FFF0D0");
    tree.nodes[tree.rootId].style.bold = false;
    tree.nodes[tree.rootId].style.borderWidth = 0.123456789;
    tree.nodes[tree.rootId].note = QStringLiteral("不修改备注");
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            auto *bold = dialog->findChild<QComboBox *>(QStringLiteral("styleBold"));
            QCOMPARE(bold->currentIndex(), 1);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!commands->canUndo() && !document->isModified());
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            auto *fill = dialog->findChild<QComboBox *>(QStringLiteral("styleFill"));
            auto *width = dialog->findChild<QLineEdit *>(QStringLiteral("styleBorderWidth"));
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            QVERIFY(fill && !fill->isEditable());
            width->setText(QStringLiteral("21"));
            buttons->button(QDialogButtonBox::Ok)->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(
                !dialog->findChild<QLabel *>(QStringLiteral("nodeStyleError"))->text().isEmpty());
            dialog->findChild<QPushButton *>(QStringLiteral("resetNodeStyle"))->click();
            buttons->button(QDialogButtonBox::Cancel)->click();
        });
    edit->trigger();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QCOMPARE(document->sessionRevision(), revision);
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QPushButton *>(QStringLiteral("resetNodeStyle"))->click();
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(document->sessionRevision(), revision + 1);
    const auto after = std::get<TreeSheet>(document->project().sheets.first());
    QVERIFY(!after.nodes.value(tree.rootId).style.bold.has_value());
    QCOMPARE(after.nodes.value(tree.rootId).note, QStringLiteral("不修改备注"));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    QVERIFY(canvasNodes(view).value(tree.rootId)->nodeStyle().bold);
    QCOMPARE(canvasNodes(view).value(tree.rootId)->nodeStyle().fill, QStringLiteral("#FFF0D0"));
    QCOMPARE(canvasNodes(view).value(tree.rootId)->nodeStyle().fontSize, 24);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
}

void TstUi::nodeStyleUneditedFontOverride_data()
{
    QTest::addColumn<QString>("family");
    QTest::newRow("explicit-empty") << QStringLiteral("");
    QTest::newRow("whitespace-only") << QStringLiteral("  ");
    QTest::newRow("padded-family") << QStringLiteral("  Microsoft YaHei  ");
}

void TstUi::nodeStyleUneditedFontOverride()
{
    QFETCH(QString, family);
    Project project = ProjectFactory::createMindmap(QStringLiteral("原样保留字体覆盖"));
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const ID rootId = tree.rootId;
    tree.nodes[rootId].style.fontFamily = family;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("原字体覆盖.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(file, project)));
    QVERIFY(std::holds_alternative<Project>(FileService::load(file)));
    MainWindow window;
    QVERIFY(window.openFile(file));
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeStyle"));
    QVERIFY(document && commands && edit);
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changes(document, &ProjectDocument::changed);
    answerNodeStyle(
        window, [](QDialog *dialog)
        { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
    edit->trigger();
    QCOMPARE(changes.count(), 0);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(!document->isModified() && !commands->canUndo());
    // 修改其他样式也不规范化未编辑的字体名；整组撤销一次恢复。
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            chooseStyleColor(dialog, "styleFill", QStringLiteral("#E7F0FF"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(changes.count(), 1);
    const auto styled = std::get<TreeSheet>(document->project().sheets.first()).nodes.value(rootId);
    QVERIFY(styled.style.fontFamily.has_value());
    QCOMPARE(styled.style.fontFamily.value(), family);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    // 即使原值是显式空串，“恢复为工作表样式”仍应清除optional覆盖。
    answerNodeStyle(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QPushButton *>(QStringLiteral("resetNodeStyle"))->click();
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QVERIFY(!std::get<TreeSheet>(document->project().sheets.first())
                 .nodes.value(rootId)
                 .style.fontFamily);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
}

void TstUi::nodeStyleMixedHundredNodes()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    Project project = canvasProject(9, 10);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const QStringList shapes{QStringLiteral("roundRect"), QStringLiteral("rect"),
                             QStringLiteral("ellipse"), QStringLiteral("diamond"),
                             QStringLiteral("parallelogram")};
    int index = 0;
    for (auto &node : tree.nodes)
    {
        node.title = QStringLiteral("混合样式长标题中文") + QString(index % 25, QChar(0x4e2d));
        node.style.shape = shapes[index % shapes.size()];
        node.style.fontSize = 12 + index % 21;
        node.style.borderWidth = 0.1 + index % 20;
        node.iconId = QStringLiteral("star");
        ++index;
    }
    document->replaceProject(project);
    document->notifyChanged();
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    const auto items = canvasNodes(view).values();
    QCOMPARE(items.size(), 100);
    for (int i = 0; i < items.size(); ++i)
        for (int j = i + 1; j < items.size(); ++j)
            QVERIFY(!items[i]->sceneBoundingRect().intersects(items[j]->sceneBoundingRect()));
    const QString capture = qEnvironmentVariable("LINGYA_STYLE_CANVAS_CAPTURE");
    if (!capture.isEmpty())
    {
        window.show();
        window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
        QTest::qWait(20);
        QVERIFY(window.grab().save(capture));
    }
}

void TstUi::nodeTagsEditUndoAndRoundTrip()
{
    MainWindow window;
    if (!qEnvironmentVariableIsEmpty("LINGYA_TAGS_DIALOG_CAPTURE"))
    {
        QFile style(QFINDTESTDATA("../resources/styles/light.qss"));
        QVERIFY(style.open(QIODevice::ReadOnly));
        window.setStyleSheet(QString::fromUtf8(style.readAll()));
    }
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeTags"));
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const ID rootId = tree.rootId;
    tree.nodes[rootId].tags = {QStringLiteral("原标签")};
    tree.nodes[rootId].note = QStringLiteral("独立备注不改");
    tree.nodes[rootId].iconId = QStringLiteral("star");
    tree.nodes[rootId].link = QStringLiteral("https://example.org");
    tree.nodes[rootId].style.fill = QStringLiteral("#E7F0FF");
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    const auto before = ProjectJson::toJson(document->project());
    const qint64 revision = document->sessionRevision();
    QSignalSpy changed(document, &ProjectDocument::changed);
    answerNodeTags(
        window,
        [](QDialog *dialog)
        {
            addDraftTag(dialog, QStringLiteral("  课程,第一类  "));
            addDraftTag(dialog, QStringLiteral("研究"));
            auto *list = dialog->findChild<QListWidget *>(QStringLiteral("nodeTags"));
            list->setCurrentRow(0);
            dialog->findChild<QPushButton *>(QStringLiteral("removeNodeTag"))->click();
            const QString capture = qEnvironmentVariable("LINGYA_TAGS_DIALOG_CAPTURE");
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(capture));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(changed.count(), 1);
    QCOMPARE(document->sessionRevision(), revision + 1);
    const auto updated =
        std::get<TreeSheet>(document->project().sheets.first()).nodes.value(rootId);
    QCOMPARE(updated.tags, QStringList({QStringLiteral("课程,第一类"), QStringLiteral("研究")}));
    QCOMPARE(updated.note, tree.nodes.value(rootId).note);
    QVERIFY(updated.iconId == tree.nodes.value(rootId).iconId);
    QVERIFY(updated.link == tree.nodes.value(rootId).link);
    QVERIFY(updated.style.fill == tree.nodes.value(rootId).style.fill);
    const auto after = ProjectJson::toJson(document->project());
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(!commands->canUndo());
    commands->redo();
    QCOMPARE(ProjectJson::toJson(document->project()), after);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("标签保存重开.lingya"));
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    QCOMPARE(ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()), after);
}

void TstUi::nodeTagsNoOpCancelAndInputMethod()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeTags"));
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.nodes[tree.rootId].tags = {QStringLiteral("含,逗号"), QStringLiteral("一行\n二行"),
                                    QStringLiteral("  原样  ")};
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("原有标签.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(file, project)));
    QVERIFY(window.openFile(file));
    const auto before = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    answerNodeTags(
        window, [](QDialog *dialog)
        { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
    edit->trigger();
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!document->isModified() && !commands->canUndo());
    answerNodeTags(
        window,
        [](QDialog *dialog)
        {
            QTimer::singleShot(0, dialog,
                               [dialog]
                               {
                                   auto *input = dialog->findChild<QInputDialog *>();
                                   QVERIFY(input);
                                   const auto close = qScopeGuard(
                                       [input]
                                       {
                                           if (input->isVisible())
                                               input->reject();
                                       });
                                   auto *line = input->findChild<QLineEdit *>();
                                   QVERIFY(line);
                                   QCOMPARE(input->okButtonText(), QStringLiteral("添加"));
                                   QCOMPARE(input->cancelButtonText(), QStringLiteral("取消"));
                                   QInputMethodEvent preedit(QStringLiteral("zhongwen"), {});
                                   QCoreApplication::sendEvent(line, &preedit);
                                   QTest::keyClick(line, Qt::Key_Return);
                                   QVERIFY(input->isVisible());
                                   QInputMethodEvent commit;
                                   commit.setCommitString(QStringLiteral("中文标签"));
                                   QCoreApplication::sendEvent(line, &commit);
                                   QTest::keyClick(line, Qt::Key_Return);
                                   QVERIFY(!input->isVisible());
                               });
            dialog->findChild<QPushButton *>(QStringLiteral("addNodeTag"))->click();
            auto *list = dialog->findChild<QListWidget *>(QStringLiteral("nodeTags"));
            QCOMPARE(list->count(), 4);
            addDraftTag(dialog, QStringLiteral("中文标签"));
            QCOMPARE(list->count(), 4);
            QVERIFY(
                !dialog->findChild<QLabel *>(QStringLiteral("nodeTagsError"))->text().isEmpty());
            addDraftTag(dialog, QStringLiteral("   "));
            QCOMPARE(list->count(), 4);
            dialog->findChild<QPushButton *>(QStringLiteral("clearNodeTags"))->click();
            QCOMPARE(list->count(), 0);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
        });
    edit->trigger();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
}

void TstUi::nodeTagsLimits_data()
{
    QTest::addColumn<bool>("tooMany");
    QTest::newRow("tag-count") << true;
    QTest::newRow("unicode-length") << false;
}

void TstUi::nodeTagsLimits()
{
    QFETCH(bool, tooMany);
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeTags"));
    const auto before = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    answerNodeTags(
        window,
        [&, tooMany](QDialog *dialog)
        {
            if (tooMany)
                for (int index = 0; index < 21; ++index)
                    addDraftTag(dialog, QStringLiteral("标签%1").arg(index));
            else
                addDraftTag(dialog, QString(31, QChar(0x4e2d)));
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            buttons->button(QDialogButtonBox::Ok)->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(
                !dialog->findChild<QLabel *>(QStringLiteral("nodeTagsError"))->text().isEmpty());
            QCOMPARE(ProjectJson::toJson(document->project()), before);
            QCOMPARE(document->sessionRevision(), revision);
            auto *list = dialog->findChild<QListWidget *>(QStringLiteral("nodeTags"));
            list->setCurrentRow(list->count() - 1);
            dialog->findChild<QPushButton *>(QStringLiteral("removeNodeTag"))->click();
            if (!tooMany)
                addDraftTag(dialog, QString(29, QChar(0x4e2d)) + QString::fromUcs4(U"😀"));
            buttons->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(document->sessionRevision(), revision + 1);
    const auto &tree = std::get<TreeSheet>(document->project().sheets.first());
    QCOMPARE(tree.nodes.value(tree.rootId).tags.size(), tooMany ? 20 : 1);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
}

void TstUi::outlineTagFilterIsTemporary()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *filter = window.findChild<QComboBox *>(QStringLiteral("outlineTagFilter"));
    auto *view = window.findChild<QGraphicsView *>(QStringLiteral("topicPreview"));
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const ID match = canvasId(QStringLiteral("leaf-0-1"));
    const ID other = canvasId(QStringLiteral("branch-1"));
    tree.nodes[match].tags = {QStringLiteral("研究")};
    tree.nodes[other].tags = {QStringLiteral("设计")};
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    const auto before = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    outline->setCurrentItem(outline->topLevelItem(0)->child(1));
    filter->setCurrentIndex(filter->findData(QStringLiteral("研究")));
    auto *root = outline->topLevelItem(0);
    QVERIFY(!root->isHidden() && !root->child(0)->isHidden());
    QVERIFY(root->child(0)->child(0)->isHidden());
    QVERIFY(!root->child(0)->child(1)->isHidden() && root->child(1)->isHidden());
    QCOMPARE(outline->currentItem()->data(0, Qt::UserRole).toString(), match);
    QCOMPARE(canvasNodes(view).size(), 7);
    window.show();
    window.findChild<QAction *>(QStringLiteral("fitTopic"))->trigger();
    QCoreApplication::processEvents();
    const QString capture = qEnvironmentVariable("LINGYA_TAGS_FILTER_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(window.grab().save(capture));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(canvasNodes(view).value(other)->pos()));
    QCOMPARE(filter->currentIndex(), 0);
    QVERIFY(!root->child(1)->isHidden());
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(!commands->canUndo() && !document->isModified());
    filter->setCurrentIndex(filter->findData(QStringLiteral("研究")));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("新会话.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(file, project)));
    QVERIFY(window.openFile(file));
    QCOMPARE(filter->currentIndex(), 0);
}

void TstUi::outlineTagFilterTracksUndoAndRemoval()
{
    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("topicOutline"));
    auto *filter = window.findChild<QComboBox *>(QStringLiteral("outlineTagFilter"));
    auto *edit = window.findChild<QAction *>(QStringLiteral("editNodeTags"));
    Project project = canvasProject();
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.nodes[canvasId(QStringLiteral("branch-0"))].tags = {QStringLiteral("唯一标签")};
    document->replaceProject(project);
    commands->clearHistory();
    document->setClean();
    document->notifyChanged();
    const auto before = ProjectJson::toJson(document->project());
    outline->setCurrentItem(outline->topLevelItem(0)->child(0));
    filter->setCurrentIndex(filter->findData(QStringLiteral("唯一标签")));
    answerNodeTags(
        window,
        [](QDialog *dialog)
        {
            dialog->findChild<QPushButton *>(QStringLiteral("clearNodeTags"))->click();
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    edit->trigger();
    QCOMPARE(filter->currentIndex(), 0);
    QCOMPARE(filter->findData(QStringLiteral("唯一标签")), -1);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QVERIFY(filter->findData(QStringLiteral("唯一标签")) > 0);
}

void TstUi::editorSheetManagementAndDeletion()
{
    MainWindow window;
    QTimer::singleShot(5000, &window,
                       []
                       {
                           if (auto *dialog =
                                   qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                           {
                               qWarning() << "超时窗口" << dialog->windowTitle();
                               dialog->reject();
                           }
                       });
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *selector = window.findChild<QComboBox *>("sheetSelector");
    const ID first = doc->project().activeSheetId;
    runEditor(window, "createSheet", "createSheetDialog", [](QDialog *) {});
    QVERIFY(!commands->canUndo());
    runEditor(
        window, "createSheet", "createSheetDialog",
        [](QDialog *dialog)
        {
            auto *kind = dialog->findChild<QComboBox *>("newSheetKind");
            kind->setCurrentIndex(kind->findData("fishbone"));
            dialog->findChild<QLineEdit *>("newSheetName")->setText(QStringLiteral("鱼骨验收"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
    QCOMPARE(doc->project().sheets.size(), 2);
    const ID second = doc->project().activeSheetId;
    QVERIFY(second != first);
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).kind, QStringLiteral("fishbone"));
    QCOMPARE(selector->currentData().toString(), second);
    QCOMPARE(canvasNodes(window.findChild<QGraphicsView *>("topicPreview")).size(), 7);
    window.findChild<QAction *>("changeSheetKind")->trigger();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).kind, QStringLiteral("mindmap"));
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).kind, QStringLiteral("fishbone"));
    answerTitleDialog(QStringLiteral("鱼骨新名称"));
    window.findChild<QAction *>("renameSheet")->trigger();
    QCOMPARE(selector->currentText(), QStringLiteral("鱼骨新名称"));
    // 切表是视图定位而非内容编辑（D-M1-08/BUG-023）：不递增修订、不压撤销记录；活动表随工程存盘，仍置脏。
    doc->setClean(); // 排除改名留下的脏标记，单独验证"切表置脏"
    const qint64 revisionBeforeSwitch = doc->sessionRevision();
    selector->setCurrentIndex(selector->findData(first));
    QCOMPARE(doc->project().activeSheetId, first);
    QCOMPARE(doc->sessionRevision(), revisionBeforeSwitch);
    QVERIFY(doc->isModified());
    // 撤销撤的仍是上一次编辑（改名）；若切表进了撤销栈，这里撤掉的会是"切表"，名字不会回退。
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).name, QStringLiteral("鱼骨验收"));
    QCOMPARE(doc->project().activeSheetId, second); // 快照撤销会带回当时的活动表
    answerTitleDialog(QStringLiteral("鱼骨新名称")); // 上面那条撤销撤掉了改名，这里改回来，继续验证改名可存盘
    window.findChild<QAction *>("renameSheet")->trigger();
    QCOMPARE(selector->currentText(), QStringLiteral("鱼骨新名称"));
    answerDeletion(QStringLiteral("取消"));
    window.findChild<QAction *>("deleteSheet")->trigger();
    QCOMPARE(doc->project().sheets.size(), 2);
    answerDeletion(QStringLiteral("删除工作表"));
    window.findChild<QAction *>("deleteSheet")->trigger();
    QCOMPARE(doc->project().sheets.size(), 1);
    commands->undo();
    QCOMPARE(doc->project().sheets.size(), 2);
    QCOMPARE(doc->project().activeSheetId, second);
    QTemporaryDir files;
    QVERIFY(window.saveProjectTo(files.filePath("sheets.lingya")));
    MainWindow reopened;
    QVERIFY(reopened.openFile(files.filePath("sheets.lingya")));
    QCOMPARE(reopened.findChild<QComboBox *>("sheetSelector")->currentText(),
             QStringLiteral("鱼骨新名称"));
}

void TstUi::editorSheetDeletionProtectsUserData_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("card") << QStringLiteral("card");
    QTest::newRow("route") << QStringLiteral("route");
    QTest::newRow("draft") << QStringLiteral("draft");
}

void TstUi::editorSheetDeletionProtectsUserData()
{
    QFETCH(QString, kind);
    MainWindow window;
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    QVERIFY(std::holds_alternative<ID>(SheetCommands(commands, doc).createSheet("mindmap")));
    Project project = doc->snapshot();
    const auto &tree = std::get<TreeSheet>(project.sheets.last());
    if (kind == "card")
    {
        ReviewCard card;
        card.id = canvasId("protected-card");
        card.sheetId = tree.id;
        card.nodeId = tree.rootId;
        card.front = "正面";
        card.back = "背面";
        card.status = "mastered";
        card.lastReviewedAt = QDateTime::currentDateTimeUtc();
        project.cards.append(card);
    }
    else if (kind == "route")
    {
        PresentationRoute route;
        route.id = canvasId("protected-route");
        route.sheetId = tree.id;
        route.title = "讲解";
        route.steps.append({canvasId("step"), tree.rootId, "我的备注"});
        project.routes.append(route);
    }
    else
    {
        TextDraft draft;
        draft.id = canvasId("protected-draft");
        draft.sourceSheetId = tree.id;
        draft.title = "文稿";
        draft.createdAt = QDateTime::currentDateTimeUtc();
        project.drafts.append(draft);
    }
    loadEditorFixture(window, project);
    QVERIFY(ProjectValidator::validate(project).isEmpty());
    const auto before = QJsonDocument(ProjectJson::toJson(doc->project())).toJson();
    answerDeletion(QStringLiteral("确定"));
    window.findChild<QAction *>("deleteSheet")->trigger();
    QCOMPARE(QJsonDocument(ProjectJson::toJson(doc->project())).toJson(), before);
    QVERIFY(!commands->canUndo());
    QVERIFY(!doc->isModified());
}

void TstUi::editorClipboardCopyAndCut()
{
    MainWindow window;
    Project project = canvasProject(3, 1);
    const auto &fixtureTree = std::get<TreeSheet>(project.sheets.first());
    Task task;
    task.id = canvasId("clipboard-task");
    task.title = fixtureTree.nodes.value(canvasId("branch-0")).title;
    task.source = TaskSource{fixtureTree.id, canvasId("branch-0")};
    project.tasks.append(task);
    ReviewCard card;
    card.id = canvasId("clipboard-card");
    card.sheetId = fixtureTree.id;
    card.nodeId = canvasId("branch-0");
    card.front = "学习记录";
    card.back = "保留";
    project.cards.append(card);
    PresentationRoute route;
    route.id = canvasId("clipboard-route");
    route.sheetId = fixtureTree.id;
    route.title = "讲解";
    route.steps.append({canvasId("clipboard-step"), canvasId("branch-0"), "讲解备注"});
    project.routes.append(route);
    loadEditorFixture(window, project);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const ID a = canvasId("branch-0"), b = canvasId("branch-1");
    chooseTopic(window, a);
    window.findChild<QAction *>("copyTopic")->trigger();
    QVERIFY(QApplication::clipboard()->mimeData()->hasFormat(Fragment::kMimeType));
    QVERIFY(QApplication::clipboard()->text().contains("  任务1-1"));
    QVERIFY(!doc->isModified());
    chooseTopic(window, b);
    window.findChild<QAction *>("pasteTopic")->trigger();
    const auto &pasted = std::get<TreeSheet>(doc->project().sheets.first());
    QCOMPARE(pasted.nodes.size(), 9);
    QCOMPARE(doc->project().tasks.size(), 2);
    QCOMPARE(doc->project().cards.size(), 1);
    QCOMPARE(doc->project().routes.size(), 1);
    QSet<ID> ids;
    for (const auto &node : pasted.nodes)
        ids.insert(node.id);
    QCOMPARE(ids.size(), 9);
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.size(), 7);
    commands->redo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.size(), 9);
    // 延迟剪切不先删源，成功粘贴保留原ID且只产生一次移动。
    chooseTopic(window, a);
    const qint64 revision = doc->sessionRevision();
    window.findChild<QAction *>("cutTopic")->trigger();
    QCOMPARE(doc->sessionRevision(), revision);
    chooseTopic(window, b);
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(a).parentId.value(), b);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    QCOMPARE(doc->project().tasks.first().id, task.id);
    QCOMPARE(doc->project().tasks.first().source->nodeId, a);
    QCOMPARE(doc->project().cards.first().nodeId, a);
    QCOMPARE(doc->project().routes.first().steps.first().nodeId, a);
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(a).parentId.value(),
             std::get<TreeSheet>(doc->project().sheets.first()).rootId);
    QTemporaryDir files;
    QVERIFY(window.saveProjectTo(files.filePath("clipboard.lingya")));
    MainWindow reopened;
    QVERIFY(reopened.openFile(files.filePath("clipboard.lingya")));
    QCOMPARE(std::get<TreeSheet>(reopened.findChild<ProjectDocument *>()->project().sheets.first())
                 .nodes.size(),
             9);
    // 跨表普通复制允许，仍重映射ID。
    chooseTopic(window, a);
    window.findChild<QAction *>("copyTopic")->trigger();
    QVERIFY(std::holds_alternative<ID>(SheetCommands(commands, doc).createSheet("mindmap")));
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).nodes.size(), 3);
    QApplication::clipboard()->clear();
}

void TstUi::editorClipboardRejectsStaleAndInvalid()
{
    MainWindow window;
    Project project = canvasProject(2, 1);
    const auto target = ProjectFactory::createMindmap(QStringLiteral("过期剪切目标"));
    const ID targetId = target.activeSheetId;
    project.sheets.append(target.sheets.first());
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    window.findChild<QAction *>("cutTopic")->trigger();
    QVERIFY(!commands->canUndo());
    chooseTopic(window, canvasId("branch-0"));
    window.findChild<QAction *>("cutTopic")->trigger();
    chooseTopic(window, canvasId("leaf-0-0"));
    window.findChild<QAction *>("pasteTopic")->trigger();
    QVERIFY(!commands->canUndo()); // 不能把父主题移入自身后代
    QVERIFY(window.renameRootTo(QStringLiteral("修订变化")));
    const qint64 revision = doc->sessionRevision();
    auto *sheets = window.findChild<QComboBox *>("sheetSelector");
    sheets->setCurrentIndex(sheets->findData(targetId));
    window.findChild<QAction *>("pasteTopic")->trigger();
    QVERIFY(window.statusBar()->currentMessage().contains(
        QStringLiteral("源工程、修订或剪贴板已变化")));
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.size(), 5);
    auto *mime = new QMimeData;
    mime->setData(Fragment::kMimeType, "{broken");
    QApplication::clipboard()->setMimeData(mime);
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(doc->sessionRevision(), revision);
    QApplication::clipboard()->clear();
}

void TstUi::editorCrossSheetCutPreservesReferences_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("导图目标") << QStringLiteral("mindmap");
    QTest::newRow("鱼骨目标已有六个同级") << QStringLiteral("fishbone");
}

void TstUi::editorCrossSheetCutPreservesReferences()
{
    QFETCH(QString, kind);
    MainWindow window;
    const auto clipboardGuard = qScopeGuard([] { QApplication::clipboard()->clear(); });
    Project project = canvasProject(3, 1);
    const ID sourceSheetId = project.activeSheetId;
    const ID moving = canvasId("branch-0"), leaf = canvasId("leaf-0-0");
    Task task;
    task.id = canvasId("cross-cut-task");
    task.title = std::get<TreeSheet>(project.sheets.first()).nodes.value(moving).title;
    task.source = TaskSource{sourceSheetId, moving};
    project.tasks.append(task);
    ReviewCard card;
    card.id = canvasId("cross-cut-card");
    card.sheetId = sourceSheetId;
    card.nodeId = leaf;
    card.front = QStringLiteral("跨表后的学习记录");
    card.back = QStringLiteral("保持原样");
    card.status = QStringLiteral("mastered");
    card.lastReviewedAt =
        QDateTime::fromString(QStringLiteral("2026-11-06T09:30:00Z"), Qt::ISODate);
    project.cards.append(card);
    const auto target = ProjectFactory::createSheet(kind, QStringLiteral("目标表"));
    QVERIFY(std::holds_alternative<Sheet>(target));
    const TreeSheet targetTree = std::get<TreeSheet>(std::get<Sheet>(target));
    const int originalSourceNodes = std::get<TreeSheet>(project.sheets.first()).nodes.size();
    const int originalTargetNodes = targetTree.nodes.size();
    project.sheets.append(std::get<Sheet>(target));
    QVERIFY(ProjectValidator::validate(project).isEmpty());
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *sheets = window.findChild<QComboBox *>("sheetSelector");
    chooseTopic(window, moving);
    window.findChild<QAction *>("cutTopic")->trigger();
    const QByteArray token =
        QApplication::clipboard()->mimeData()->data("application/x-lingya-cut-token");
    QVERIFY(!token.isEmpty());
    const qint64 revision = doc->sessionRevision();
    sheets->setCurrentIndex(sheets->findData(targetTree.id));
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
    const auto before = ProjectJson::toJson(doc->project());
    window.findChild<QAction *>("pasteTopic")->trigger();
    const auto &sourceAfter = std::get<TreeSheet>(doc->project().sheets.first());
    const auto &targetAfter = std::get<TreeSheet>(doc->project().sheets.last());
    QCOMPARE(sourceAfter.nodes.size(), originalSourceNodes - 2);
    QCOMPARE(targetAfter.nodes.size(), originalTargetNodes + 2);
    QVERIFY(!sourceAfter.nodes.contains(moving));
    QVERIFY(targetAfter.nodes.contains(moving));
    QCOMPARE(targetAfter.nodes.value(moving).parentId.value(), targetTree.rootId);
    QCOMPARE(targetAfter.nodes.value(moving).order, originalTargetNodes - 1);
    QCOMPARE(targetAfter.nodes.value(leaf).parentId.value(), moving);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    QCOMPARE(doc->project().tasks.size(), 1);
    QCOMPARE(doc->project().tasks.first().id, task.id);
    QCOMPARE(doc->project().tasks.first().source->sheetId, targetTree.id);
    QCOMPARE(doc->project().tasks.first().source->nodeId, moving);
    QCOMPARE(doc->project().cards.size(), 1);
    QCOMPARE(doc->project().cards.first().id, card.id);
    QCOMPARE(doc->project().cards.first().sheetId, targetTree.id);
    QCOMPARE(doc->project().cards.first().nodeId, leaf);
    QCOMPARE(doc->project().cards.first().status, card.status);
    QCOMPARE(doc->project().cards.first().lastReviewedAt, card.lastReviewedAt);
    QVERIFY(ProjectValidator::validate(doc->project()).isEmpty());
    QVERIFY(!QApplication::clipboard()->mimeData()->hasFormat("application/x-lingya-cut-token"));
    const auto after = ProjectJson::toJson(doc->project());
    commands->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    QVERIFY(!commands->canUndo());
    commands->redo();
    QCOMPARE(ProjectJson::toJson(doc->project()), after);
    QTemporaryDir files;
    const QString path = files.filePath("cross-sheet-cut.lingya");
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    QCOMPARE(ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()),
             ProjectJson::toJson(doc->project()));
    // 再次粘贴已是普通复制：原移动节点保留，任务复制，学习卡片不重复。
    chooseTopic(window, targetTree.rootId);
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.last()).nodes.size(),
             originalTargetNodes + 4);
    QCOMPARE(doc->project().tasks.size(), 2);
    QCOMPARE(doc->project().cards.size(), 1);
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.last()).nodes.contains(moving));
}

void TstUi::editorCrossSheetCutImpactKeepsToken_data()
{
    QTest::addColumn<bool>("draft");
    QTest::newRow("讲解路线") << false;
    QTest::newRow("文稿来源") << true;
}

void TstUi::editorCrossSheetCutImpactKeepsToken()
{
    QFETCH(bool, draft);
    MainWindow window;
    const auto clipboardGuard = qScopeGuard([] { QApplication::clipboard()->clear(); });
    Project project = canvasProject(2, 1);
    const ID sourceSheetId = project.activeSheetId;
    const ID moving = canvasId("branch-0");
    const QString title = QStringLiteral("仍需保留的来源引用");
    if (draft)
    {
        TextDraft document;
        document.id = canvasId("cross-cut-draft");
        document.sourceSheetId = sourceSheetId;
        document.title = title;
        document.createdAt =
            QDateTime::fromString(QStringLiteral("2026-11-06T09:30:00Z"), Qt::ISODate);
        document.sections.append(
            {QStringLiteral("节"), QStringLiteral("正文"), {moving}, QStringLiteral("source")});
        project.drafts.append(document);
    }
    else
    {
        PresentationRoute route;
        route.id = canvasId("cross-cut-route");
        route.sheetId = sourceSheetId;
        route.title = title;
        route.steps.append({canvasId("cross-cut-step"), moving, QStringLiteral("讲解备注")});
        project.routes.append(route);
    }
    const Project target = ProjectFactory::createMindmap(QStringLiteral("影响阻断目标"));
    project.sheets.append(target.sheets.first());
    QVERIFY(ProjectValidator::validate(project).isEmpty());
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *sheets = window.findChild<QComboBox *>("sheetSelector");
    chooseTopic(window, moving);
    window.findChild<QAction *>("cutTopic")->trigger();
    const QByteArray token =
        QApplication::clipboard()->mimeData()->data("application/x-lingya-cut-token");
    sheets->setCurrentIndex(sheets->findData(target.activeSheetId));
    const auto before = ProjectJson::toJson(doc->project());
    const qint64 revision = doc->sessionRevision();
    const bool dirty = doc->isModified();
    window.findChild<QAction *>("pasteTopic")->trigger();
    QVERIFY(!QApplication::activeModalWidget());
    auto *notice = window.findChild<QLabel *>("canvasNotice");
    QVERIFY(notice);
    const auto message = notice->text();
    QVERIFY(message.contains(title));
    QVERIFY(message.contains(QStringLiteral("源节点保留")));
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(doc->isModified(), dirty);
    QVERIFY(!commands->canUndo());
    QCOMPARE(QApplication::clipboard()->mimeData()->data("application/x-lingya-cut-token"), token);
    // 阻断后令牌仍可用于原表的合法移动，不要求再次剪切。
    sheets->setCurrentIndex(sheets->findData(sourceSheetId));
    chooseTopic(window, canvasId("branch-1"));
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(doc->sessionRevision(), revision + 1);
    QCOMPARE(
        std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(moving).parentId.value(),
        canvasId("branch-1"));
    QVERIFY(!QApplication::clipboard()->mimeData()->hasFormat("application/x-lingya-cut-token"));
}

void TstUi::editorCanvasDragKeepsIdsAndRepairsFrames()
{
    MainWindow window;
    Project project = canvasProject(3, 0);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.layout = "right";
    const ID a = canvasId("branch-0"), b = canvasId("branch-1"), c = canvasId("branch-2");
    GroupAnnotation frame{canvasId("frame"), tree.rootId, "boundary", {a, b}, "外框", "#247A62"};
    tree.annotations.append(frame);
    loadEditorFixture(window, project);
    window.show();
    QTest::qWait(30);
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    window.findChild<QAction *>("fitTopic")->trigger();
    const auto items = canvasNodes(view);
    const QPoint start = view->mapFromScene(items.value(a)->pos()),
                 end = view->mapFromScene(items.value(c)->pos());
    const qint64 beforeDrag = window.findChild<ProjectDocument *>()->sessionRevision();
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::AltModifier, start);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(view->viewport(), &leave);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::AltModifier, end);
    QCOMPARE(window.findChild<ProjectDocument *>()->sessionRevision(), beforeDrag);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::AltModifier, start);
    QTest::mouseMove(view->viewport(), end);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::AltModifier, end);
    auto *doc = window.findChild<ProjectDocument *>();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(a).parentId.value(), c);
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).annotations.isEmpty());
    window.findChild<CommandService *>()->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).annotations.size(), 1);
    int frames = 0;
    for (auto *item : view->scene()->items())
        frames += item->data(0).toString() == "boundary";
    QCOMPARE(frames, 1);
}

void TstUi::editorGlobalStylePrecedenceAndRoundTrip()
{
    MainWindow window;
    Project project = canvasProject(2, 0);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.nodes[canvasId("branch-0")].style.fill = "#FFF0D0";
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    runEditor(window, "editSheetStyle", "sheetStyleDialog", [](QDialog *dialog)
              { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
    QVERIFY(!commands->canUndo());
    runEditor(window, "editSheetStyle", "sheetStyleDialog",
              [](QDialog *dialog)
              {
                  dialog->findChild<QLineEdit *>("styleBorderWidth")->setText("0.05");
                  dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                  QVERIFY(dialog->isVisible());
                  QVERIFY(!dialog->findChild<QLabel *>("nodeStyleError")->text().isEmpty());
              });
    QVERIFY(!commands->canUndo());
    runEditor(window, "editSheetStyle", "sheetStyleDialog",
              [](QDialog *dialog)
              {
                  chooseStyleColor(dialog, "styleFill", QStringLiteral("#E7F0FF"));
                  chooseStyleColor(dialog, "sheetEdgeColor", QStringLiteral("#406080"));
                  auto *shape = dialog->findChild<QComboBox *>("styleShape");
                  shape->setCurrentIndex(shape->findData(QStringLiteral("cutRect")));
                  dialog->findChild<QCheckBox *>("sheetEdgeDashed")->setChecked(true);
                  dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
              });
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    QCOMPARE(canvasNodes(view).value(canvasId("branch-0"))->nodeStyle().fill,
             QStringLiteral("#FFF0D0"));
    QCOMPARE(canvasNodes(view).value(canvasId("branch-1"))->nodeStyle().fill,
             QStringLiteral("#E7F0FF"));
    QCOMPARE(canvasNodes(view).value(canvasId("branch-1"))->nodeStyle().shape,
             QStringLiteral("cutRect"));
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).defaultEdgeStyle.dashed);
    commands->undo();
    QVERIFY(!commands->canUndo());
    commands->redo();
    QTemporaryDir files;
    QVERIFY(window.saveProjectTo(files.filePath("styles.lingya")));
    MainWindow reopened;
    QVERIFY(reopened.openFile(files.filePath("styles.lingya")));
    QCOMPARE(ProjectJson::toJson(doc->project()),
             ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()));
}

void TstUi::editorRelationsAndCommentsRoundTrip()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 0));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const ID a = canvasId("branch-0"), b = canvasId("branch-1");
    runEditor(
        window, "editRelations", "relationsDialog",
        [&](QDialog *dialog)
        {
            auto *source = dialog->findChild<QComboBox *>("relationSource");
            auto *target = dialog->findChild<QComboBox *>("relationTarget");
            source->setCurrentIndex(source->findData(a));
            target->setCurrentIndex(target->findData(b));
            dialog->findChild<QLineEdit *>("relationLabel")->setText(QStringLiteral("先修关系"));
            dialog->findChild<QPushButton *>("applyRecord")->click();
            QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).relations.size(), 1);
            auto *list = dialog->findChild<QListWidget *>("records");
            list->itemClicked(list->item(0));
            chooseStyleColor(dialog, "relationColor", QStringLiteral("#406080"));
            auto *arrow = dialog->findChild<QComboBox *>("relationArrow");
            arrow->setCurrentIndex(arrow->findData("both"));
            dialog->findChild<QPushButton *>("applyRecord")->click();
            QCOMPARE(
                std::get<TreeSheet>(doc->project().sheets.first()).relations.first().style.color,
                QStringLiteral("#406080"));
        });
    int arrows = 0, labels = 0;
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    for (auto *item : view->scene()->items())
    {
        arrows += item->data(0).toString() == "relationArrow";
        labels += item->data(0).toString() == "relationLabel";
    }
    QCOMPARE(arrows, 2);
    QCOMPARE(labels, 1);
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).relations.first().arrow,
             QStringLiteral("end"));
    commands->redo();
    chooseTopic(window, a);
    runEditor(window, "editComments", "commentsDialog",
              [](QDialog *dialog)
              {
                  dialog->findChild<QPlainTextEdit *>("commentBody")
                      ->setPlainText(QStringLiteral("取消的批注草稿"));
              });
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).comments.isEmpty());
    runEditor(window, "editComments", "commentsDialog",
              [&](QDialog *dialog)
              {
                  dialog->findChild<QLineEdit *>("commentAuthor")->setText(QStringLiteral("甲"));
                  auto *body = dialog->findChild<QPlainTextEdit *>("commentBody");
                  body->setPlainText(QString());
                  dialog->findChild<QPushButton *>("applyRecord")->click();
                  QVERIFY(!dialog->findChild<QLabel *>("editorError")->text().isEmpty());
                  body->setPlainText(QStringLiteral("请补充来源\n第二行批注"));
                  dialog->findChild<QPushButton *>("applyRecord")->click();
                  auto *list = dialog->findChild<QListWidget *>("records");
                  QCOMPARE(list->count(), 1);
                  list->itemClicked(list->item(0));
                  dialog->findChild<QPushButton *>("removeRecord")->click();
              });
    const auto &comment = std::get<TreeSheet>(doc->project().sheets.first()).comments.first();
    QVERIFY(comment.resolved);
    QVERIFY(comment.createdAt.isValid());
    QVERIFY(comment.updatedAt.isValid());
    QCOMPARE(comment.author, QStringLiteral("甲"));
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(a).note.isEmpty());
    commands->undo();
    QVERIFY(!std::get<TreeSheet>(doc->project().sheets.first()).comments.first().resolved);
    commands->redo();
    QTemporaryDir files;
    QVERIFY(window.saveProjectTo(files.filePath("relations-comments.lingya")));
    MainWindow reopened;
    QVERIFY(reopened.openFile(files.filePath("relations-comments.lingya")));
    QCOMPARE(ProjectJson::toJson(doc->project()),
             ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()));
    runEditor(window, "editRelations", "relationsDialog",
              [](QDialog *dialog)
              {
                  auto *list = dialog->findChild<QListWidget *>("records");
                  list->itemClicked(list->item(0));
                  dialog->findChild<QPushButton *>("removeRecord")->click();
              });
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).relations.isEmpty());
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).relations.size(), 1);
}

void TstUi::editorAnnotationsFollowStructure()
{
    MainWindow window;
    Project project = canvasProject(3, 1);
    std::get<TreeSheet>(project.sheets.first()).layout = "right";
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const auto addAnnotation = [&](const QString &kind)
    {
        runEditor(
            window, "editAnnotations", "annotationsDialog",
            [&](QDialog *dialog)
            {
                auto *choice = dialog->findChild<QComboBox *>("annotationKind");
                choice->setCurrentIndex(choice->findData(kind));
                auto *list = dialog->findChild<QListWidget *>("annotationMembers");
                QCOMPARE(list->count(), 3);
                list->item(0)->setSelected(true);
                list->item(2)->setSelected(true);
                dialog->findChild<QPushButton *>("applyRecord")->click();
                QVERIFY(!dialog->findChild<QLabel *>("editorError")->text().isEmpty());
                QVERIFY(!commands->canUndo() ||
                        !std::get<TreeSheet>(doc->project().sheets.first()).annotations.isEmpty());
                list->item(1)->setSelected(true);
                dialog->findChild<QLineEdit *>("annotationText")
                    ->setText(QStringLiteral("连续分支概要") + QString(180, QChar(0x4E2D)));
                dialog->findChild<QPushButton *>("applyRecord")->click();
            });
    };
    addAnnotation("boundary");
    addAnnotation("summary");
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).annotations.size(), 2);
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    int frames = 0, summaries = 0;
    for (auto *item : view->scene()->items())
    {
        frames += item->data(0).toString() == "boundary";
        summaries += item->data(0).toString() == "summary";
        if (item->data(0).toString() == "annotationLabel")
            for (auto *node : canvasNodes(view))
                QVERIFY(!item->sceneBoundingRect().intersects(node->sceneBoundingRect()));
    }
    QCOMPARE(frames, 1);
    QCOMPARE(summaries, 1);
    const QString capture = qEnvironmentVariable("LINGYA_EDITOR_CAPTURE");
    if (!capture.isEmpty())
    {
        window.show();
        QTest::qWait(30);
        window.findChild<QAction *>("fitTopic")->trigger();
        QVERIFY(window.grab().save(capture));
    }
    const ID sheetId = doc->project().activeSheetId;
    NodeCommands nodes(commands, doc);
    QVERIFY(std::holds_alternative<bool>(nodes.deleteSubtree(sheetId, canvasId("branch-2"))));
    QCOMPARE(
        std::get<TreeSheet>(doc->project().sheets.first()).annotations.first().memberIds.size(), 2);
    frames = 0;
    for (auto *item : view->scene()->items())
        frames += item->data(0).toString() == "boundary";
    QCOMPARE(frames, 1);
    QVERIFY(std::holds_alternative<bool>(
        nodes.moveSubtree(sheetId, canvasId("branch-0"), canvasId("branch-1"))));
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).annotations.isEmpty());
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).annotations.size(), 2);
    QTemporaryDir files;
    QVERIFY(window.saveProjectTo(files.filePath("annotations.lingya")));
    MainWindow reopened;
    QVERIFY(reopened.openFile(files.filePath("annotations.lingya")));
    QCOMPARE(ProjectJson::toJson(doc->project()),
             ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()));
}

void TstUi::editorAnnotationEditDeleteAndThemeColor()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 0));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    runEditor(
        window, "editAnnotations", "annotationsDialog",
        [&](QDialog *dialog)
        {
            auto *members = dialog->findChild<QListWidget *>("annotationMembers");
            members->item(0)->setSelected(true);
            members->item(1)->setSelected(true);
            dialog->findChild<QLineEdit *>("annotationText")->setText(QStringLiteral("原外框"));
            dialog->findChild<QPushButton *>("applyRecord")->click();
            auto *list = dialog->findChild<QListWidget *>("records");
            list->itemClicked(list->item(0));
            dialog->findChild<QLineEdit *>("annotationText")
                ->setText(QStringLiteral("修改后的外框"));
            chooseStyleColor(dialog, "annotationColor", QStringLiteral("#406080"));
            dialog->findChild<QPushButton *>("applyRecord")->click();
            QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).annotations.first().text,
                     QStringLiteral("修改后的外框"));
            list->itemClicked(list->item(0));
            dialog->findChild<QComboBox *>("annotationColor")->setCurrentIndex(0);
            dialog->findChild<QPushButton *>("applyRecord")->click();
            const auto &tree = std::get<TreeSheet>(doc->project().sheets.first());
            // 留空=跟随主题色：界面写空串而不是把当前主题色冻进批注（§44；渲染回退到 defaultEdgeStyle.color）
            QVERIFY(tree.annotations.first().color.isEmpty());
            const auto loaded = ProjectJson::fromObject(ProjectJson::toJson(doc->project()));
            QVERIFY(std::holds_alternative<Project>(loaded));
            const auto *view = window.findChild<QGraphicsView *>("topicPreview");
            const QRectF rootBounds =
                canvasNodes(const_cast<QGraphicsView *>(view))
                    .value(std::get<TreeSheet>(doc->project().sheets.first()).rootId)
                    ->sceneBoundingRect();
            for (auto *item : view->scene()->items())
                if (item->data(0).toString() == "boundary")
                    QVERIFY(!item->sceneBoundingRect().intersects(rootBounds));
            list->itemClicked(list->item(0));
            dialog->findChild<QPushButton *>("removeRecord")->click();
        });
    QVERIFY(std::get<TreeSheet>(doc->project().sheets.first()).annotations.isEmpty());
    commands->undo();
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).annotations.size(), 1);
}

void TstUi::editorFilterRestoresExpansionAndKeepsNewChild()
{
    MainWindow window;
    Project project = canvasProject(2, 1);
    std::get<TreeSheet>(project.sheets.first()).nodes[canvasId("leaf-0-0")].tags = {
        QStringLiteral("研究")};
    loadEditorFixture(window, project);
    auto *outline = window.findChild<QTreeWidget *>("topicOutline");
    auto *filter = window.findChild<QComboBox *>("outlineTagFilter");
    chooseTopic(window, canvasId("branch-0"));
    outline->currentItem()->setExpanded(false);
    filter->setCurrentIndex(filter->findData(QStringLiteral("研究")));
    QVERIFY(outline->topLevelItem(0)->child(0)->isExpanded());
    filter->setCurrentIndex(0);
    QVERIFY(!outline->topLevelItem(0)->child(0)->isExpanded());
    filter->setCurrentIndex(filter->findData(QStringLiteral("研究")));
    chooseTopic(window, canvasId("leaf-0-0"));
    window.findChild<QAction *>("addChildTopic")->trigger();
    answerCanvasTitle(window, QStringLiteral("无标签的新主题"));
    QCOMPARE(filter->currentData().toString(), QStringLiteral("研究"));
    QCOMPARE(std::get<TreeSheet>(window.findChild<ProjectDocument *>()->project().sheets.first())
                 .nodes.size(),
             6);
    window.findChild<CommandService *>()->undo();
    QCOMPARE(filter->currentData().toString(), QStringLiteral("研究"));
    filter->setCurrentIndex(0);
    QVERIFY(!outline->topLevelItem(0)->child(0)->isExpanded());
}

void TstUi::editorGanttDatesUseCommand()
{
    MainWindow window;
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const auto result = TaskCommands(commands, doc).addTask(QStringLiteral("可拖动任务"));
    QVERIFY(std::holds_alternative<ID>(result));
    window.findChild<QAction *>("showGantt")->trigger();
    auto *view = window.findChild<GanttView *>();
    QVERIFY(view);
    const qint64 revision = doc->sessionRevision();
    view->taskDatesEdited(std::get<ID>(result), QDate(2026, 10, 30), QDate(2026, 11, 2));
    QCOMPARE(doc->project().tasks.first().startDate.value(), QDate(2026, 10, 30));
    QCOMPARE(doc->sessionRevision(), revision + 1);
    commands->undo();
    QVERIFY(!doc->project().tasks.first().startDate.has_value());
    commands->redo();
    QCOMPARE(view->tasks().first().endDate.value(), QDate(2026, 11, 2));
    answerDeletion(QStringLiteral("确定"));
    view->taskDatesEdited(std::get<ID>(result), QDate(2026, 11, 10), QDate(2026, 11, 2));
    QCOMPARE(view->tasks().first().startDate.value(), QDate(2026, 10, 30));
}

void TstUi::cutTokenSurvivesSheetRoundTrip()
{
    MainWindow window;
    Project project = canvasProject(3, 1);
    const ID first = project.activeSheetId;
    const Sheet other = ProjectFactory::createFlowchart(QStringLiteral("只看一眼")).sheets.first();
    const ID second = std::get<FlowSheet>(other).id;
    project.sheets.append(other);
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *sheets = window.findChild<QComboBox *>("sheetSelector");
    QVERIFY(sheets);
    const ID source = canvasId("branch-0"), target = canvasId("branch-1");
    chooseTopic(window, source);
    window.findChild<QAction *>("cutTopic")->trigger();
    const qint64 revision = doc->sessionRevision();
    sheets->setCurrentIndex(sheets->findData(second));
    QCOMPARE(doc->sessionRevision(), revision);
    sheets->setCurrentIndex(sheets->findData(first));
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
    chooseTopic(window, target);
    window.findChild<QAction *>("pasteTopic")->trigger();
    QCOMPARE(
        std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(source).parentId.value(),
        target);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    commands->undo();
    QCOMPARE(
        std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(source).parentId.value(),
        std::get<TreeSheet>(doc->project().sheets.first()).rootId);
    QVERIFY(!commands->canUndo());
}

void TstUi::flowNodesShapesAndNoOp()
{
    MainWindow window;
    loadEditorFixture(window, ProjectFactory::createFlowchart(QStringLiteral("流程图编辑")));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    const QStringList roles{"start", "end", "process", "decision", "io"};
    const QStringList shapes{"capsule", "capsule", "rect", "diamond", "parallelogram"};
    for (int i = 0; i < roles.size(); ++i)
    {
        const qint64 revision = doc->sessionRevision();
        runEditor(
            window, "addFlowNode", "flowNodeDialog",
            [&, i](QDialog *dialog)
            {
                dialog->findChild<QPlainTextEdit *>("flowTitle")
                    ->setPlainText(QStringLiteral("多行中文流程%1\n第二行").arg(i));
                auto *role = dialog->findChild<QComboBox *>("flowRole");
                role->setCurrentIndex(role->findData(roles.at(i)));
                dialog->findChild<QDoubleSpinBox *>("flowX")->setValue(i * 400.0);
                dialog->findChild<QDoubleSpinBox *>("flowY")->setValue(100.0);
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
        QCOMPARE(doc->sessionRevision(), revision + 1);
        const auto *selected = window.findChild<QTreeWidget *>("topicOutline")->currentItem();
        QVERIFY(selected);
        const ID id = selected->data(0, Qt::UserRole).toString();
        QCOMPARE(canvasNodes(view).value(id)->nodeStyle().shape, shapes.at(i));
        const auto before = ProjectJson::toJson(doc->project());
        runEditor(
            window, "editFlowNode", "flowNodeDialog", [](QDialog *dialog)
            { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
        QCOMPARE(ProjectJson::toJson(doc->project()), before);
        QCOMPARE(doc->sessionRevision(), revision + 1);
        commands->undo();
        QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).nodes.size(), i + 1);
        commands->redo();
    }
    // 未编辑坐标不把原有高精度值截断为表单显示精度。
    Project precise = doc->snapshot();
    auto &flow = std::get<FlowSheet>(precise.sheets.first());
    flow.nodes.first().position = {12.1234567, -34.9876543};
    loadEditorFixture(window, precise);
    const auto before = ProjectJson::toJson(doc->project());
    runEditor(window, "editFlowNode", "flowNodeDialog", [](QDialog *dialog)
              { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    runEditor(window, "addFlowNode", "flowNodeDialog",
              [](QDialog *dialog)
              {
                  dialog->findChild<QPlainTextEdit *>("flowTitle")
                      ->setPlainText(QStringLiteral("取消不会新增"));
                  dialog->reject();
              });
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    // 动作可被宿主隐藏/迁移；缺失时刷新不应崩溃。
    delete window.findChild<QAction *>("renameTopic");
    doc->notifyChanged();
}

void TstUi::flowEdgesEditCycleAndRoundTrip()
{
    MainWindow window;
    Project project = ProjectFactory::createFlowchart(QStringLiteral("判断分支和回路"));
    auto &flow = std::get<FlowSheet>(project.sheets.first());
    const ID start = flow.nodes.firstKey(), decision = canvasId("decision"),
             end = canvasId("flow-end");
    FlowNode node;
    node.id = decision;
    node.title = QStringLiteral("是否通过？");
    node.role = "decision";
    node.position = {0, 200};
    flow.nodes.insert(node.id, node);
    node.id = end;
    node.title = QStringLiteral("结束");
    node.role = "end";
    node.position = {300, 500};
    flow.nodes.insert(node.id, node);
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const auto addEdge = [&](const ID &a, const ID &b, const QString &label)
    {
        runEditor(
            window, "editFlowEdges", "flowEdgeDialog",
            [&](QDialog *dialog)
            {
                auto *source = dialog->findChild<QComboBox *>("flowSource");
                auto *target = dialog->findChild<QComboBox *>("flowTarget");
                source->setCurrentIndex(source->findData(a));
                target->setCurrentIndex(target->findData(b));
                dialog->findChild<QLineEdit *>("flowEdgeLabel")->setText(label);
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
            });
    };
    addEdge(start, decision, QStringLiteral("开始判断"));
    addEdge(decision, end, QStringLiteral("是"));
    addEdge(decision, start, QStringLiteral("否，重试"));
    addEdge(decision, decision, QStringLiteral("自环"));
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).edges.size(), 4);
    const qint64 revision = doc->sessionRevision();
    addEdge(start, decision, QStringLiteral("重复应拒绝"));
    QCOMPARE(doc->sessionRevision(), revision);
    const ID edge = std::get<FlowSheet>(doc->project().sheets.first()).edges.at(1).id;
    runEditor(
        window, "editFlowEdges", "flowEdgeDialog",
        [&](QDialog *dialog)
        {
            auto *record = dialog->findChild<QComboBox *>("flowEdgeRecord");
            record->setCurrentIndex(record->findData(edge));
            auto *arrows = dialog->findChild<QComboBox *>("flowArrow");
            arrows->setCurrentIndex(arrows->findData("both"));
            auto *from = dialog->findChild<QComboBox *>("flowSourcePort");
            from->setCurrentIndex(from->findData("left"));
            dialog->findChild<QLineEdit *>("flowEdgeLabel")->setText(QStringLiteral("是，通过"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
        });
    QCOMPARE(doc->sessionRevision(), revision + 1);
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).edges.at(1).arrow,
             QStringLiteral("both"));
    commands->undo();
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).edges.at(1).label,
             QStringLiteral("是"));
    commands->redo();
    QTemporaryDir files;
    const QString path = files.filePath(QStringLiteral("分支回路.lingya"));
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    const auto &again =
        std::get<FlowSheet>(reopened.findChild<ProjectDocument *>()->project().sheets.first());
    QCOMPARE(again.edges.size(), 4);
    QCOMPARE(again.edges.at(1).label, QStringLiteral("是，通过"));
    QCOMPARE(again.edges.at(1).arrow, QStringLiteral("both"));
    auto *view = reopened.findChild<QGraphicsView *>("topicPreview");
    int lines = 0;
    for (auto *item : view->scene()->items())
        if (!item->parentItem() && item->data(0x21C1).isValid())
        {
            auto *line = dynamic_cast<QGraphicsPathItem *>(item);
            QVERIFY(line);
            QVERIFY(line->path().length() > 0);
            ++lines;
            for (const auto *nodeItem : canvasNodes(view))
                for (int step = 0; step <= 200; ++step)
                    QVERIFY(!nodeItem->mapRectToScene(nodeItem->nodeRect())
                                 .adjusted(3, 3, -3, -3)
                                 .contains(line->path().pointAtPercent(step / 200.0)));
        }
    QCOMPARE(lines, 4);
    const QString capture = qEnvironmentVariable("LINGYA_FLOW_CAPTURE");
    if (!capture.isEmpty())
    {
        reopened.show();
        reopened.findChild<QAction *>("fitTopic")->trigger();
        QTest::qWait(30);
        QVERIFY(reopened.grab().save(capture));
    }
    chooseTopic(window, decision);
    const auto unchanged = ProjectJson::toBytes(doc->project());
    answerDeletion(QStringLiteral("取消"));
    window.findChild<QAction *>("deleteTopic")->trigger();
    QCOMPARE(ProjectJson::toBytes(doc->project()), unchanged);
    answerDeletion(QStringLiteral("删除"));
    window.findChild<QAction *>("deleteTopic")->trigger();
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).nodes.size(), 2);
    QVERIFY(std::get<FlowSheet>(doc->project().sheets.first()).edges.isEmpty());
    commands->undo();
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).edges.size(), 4);
}

void TstUi::flowDragAndLayoutAreSingleTransactions()
{
    MainWindow window;
    Project project = ProjectFactory::createFlowchart(QStringLiteral("自由坐标"));
    auto &flow = std::get<FlowSheet>(project.sheets.first());
    const ID id = flow.nodes.firstKey();
    loadEditorFixture(window, project);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    auto *viewport = view->viewport();
    const QPoint press = view->mapFromScene(canvasNodes(view).value(id)->pos());
    const QPoint release = press + QPoint(83, 67);
    window.findChild<QAction *>("flowSnap")->setChecked(true);
    const qint64 revision = doc->sessionRevision();
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, press);
    QMouseEvent move(QEvent::MouseMove, release, viewport->mapToGlobal(release), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &move);
    QCOMPARE(doc->sessionRevision(), revision);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, release);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    const auto position =
        std::get<FlowSheet>(doc->project().sheets.first()).nodes.value(id).position;
    QCOMPARE(std::fmod(position.x(), 20.0), 0.0);
    QCOMPARE(std::fmod(position.y(), 20.0), 0.0);
    commands->undo();
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).nodes.value(id).position,
             QPointF());
    QVERIFY(!commands->canUndo());
    commands->redo();
    window.findChild<QAction *>("layoutFlow")->trigger();
    QCOMPARE(doc->sessionRevision(), revision + 4);
    commands->undo();
    QCOMPARE(std::get<FlowSheet>(doc->project().sheets.first()).nodes.value(id).position, position);
    // 离开画布撤掉预览，不产生一次内容编辑。
    const QPoint nextPress = view->mapFromScene(canvasNodes(view).value(id)->pos());
    const qint64 beforeLeave = doc->sessionRevision();
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, nextPress);
    QMouseEvent nextMove(QEvent::MouseMove, nextPress + QPoint(60, 20),
                         viewport->mapToGlobal(nextPress + QPoint(60, 20)), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &nextMove);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(viewport, &leave);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, nextPress + QPoint(60, 20));
    QCOMPARE(doc->sessionRevision(), beforeLeave);
    QCOMPARE(canvasNodes(view).value(id)->pos(), position);
    delete window.findChild<QAction *>("flowSnap");
    const QPoint freePress = view->mapFromScene(canvasNodes(view).value(id)->pos());
    const QPoint freeEnd = freePress + QPoint(45, 30);
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, freePress);
    QMouseEvent freeMove(QEvent::MouseMove, freeEnd, viewport->mapToGlobal(freeEnd), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &freeMove);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, freeEnd);
    QCOMPARE(doc->sessionRevision(), beforeLeave + 1);
    QVERIFY(std::get<FlowSheet>(doc->project().sheets.first()).nodes.value(id).position !=
            position);
}

void TstUi::flowPortsCreateEdgeAndCancel()
{
    MainWindow window;
    Project project = ProjectFactory::createFlowchart(QStringLiteral("端口连线"));
    auto &flow = std::get<FlowSheet>(project.sheets.first());
    const ID first = flow.nodes.firstKey();
    FlowNode node;
    node.id = canvasId("port-target");
    node.title = QStringLiteral("处理");
    node.position = {0, 250};
    const ID second = node.id;
    flow.nodes.insert(node.id, node);
    loadEditorFixture(window, project);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    const auto items = canvasNodes(view);
    const QPoint a = view->mapFromScene(
        items.value(first)->mapToScene(QPointF(0, items.value(first)->nodeRect().bottom())));
    const QPoint b = view->mapFromScene(
        items.value(second)->mapToScene(QPointF(0, items.value(second)->nodeRect().top())));
    const qint64 revision = doc->sessionRevision();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, a);
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, b);
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(doc->sessionRevision(), revision);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, a);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, b);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    const auto &edge = std::get<FlowSheet>(doc->project().sheets.first()).edges.first();
    QCOMPARE(edge.sourcePort, QStringLiteral("bottom"));
    QCOMPARE(edge.targetPort, QStringLiteral("top"));
    window.findChild<CommandService *>()->undo();
    QVERIFY(std::get<FlowSheet>(doc->project().sheets.first()).edges.isEmpty());
}

void TstUi::offlineTasksMilestoneAndSelection()
{
    MainWindow window;
    Project project = canvasProject(2, 1);
    const ID branch = canvasId("branch-0");
    std::get<TreeSheet>(project.sheets.first()).nodes[branch].title =
        QStringLiteral("多行中文标题\n第二行文字\n第三行文字");
    loadEditorFixture(window, project);
    chooseTopic(window, branch);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *table = window.findChild<QTableView *>("taskTable");
    window.findChild<QAction *>("linkSelectedTask")->trigger();
    QCOMPARE(doc->project().tasks.size(), 1);
    const ID task = doc->project().tasks.first().id;
    auto *badgeView = window.findChild<QGraphicsView *>("topicPreview");
    bool foundBadge = false;
    for (auto *item : badgeView->scene()->items())
        if (item->data(MainWindow::kTaskBadgeRole).toString() == task)
        {
            const auto *node = dynamic_cast<NodeItem *>(item->parentItem());
            QVERIFY(node);
            QVERIFY(!item->sceneBoundingRect().intersects(node->mapRectToScene(node->textRect())));
            foundBadge = true;
        }
    QVERIFY(foundBadge);
    const QString badgeCapture = qEnvironmentVariable("LINGYA_TASK_BADGE_CAPTURE");
    if (!badgeCapture.isEmpty())
    {
        window.show();
        window.findChild<QAction *>("fitTopic")->trigger();
        QTest::qWait(30);
        QVERIFY(window.grab().save(badgeCapture));
    }
    const qint64 revision = doc->sessionRevision();
    runEditor(
        window, "editTaskProperties", "taskDialog",
        [&](QDialog *dialog)
        {
            dialog->findChild<QLineEdit *>("taskTitle")
                ->setText(QStringLiteral("已同步的任务名称"));
            dialog->findChild<QPushButton *>("renameTask")->click();
            QCOMPARE(doc->sessionRevision(), revision + 1);
            QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(branch).title,
                     QStringLiteral("已同步的任务名称"));
            dialog->findChild<QCheckBox *>("taskScheduled")->setChecked(true);
            dialog->findChild<QDateEdit *>("taskStart")->setDate(QDate(2026, 10, 31));
            dialog->findChild<QDateEdit *>("taskEnd")->setDate(QDate(2026, 11, 2));
            dialog->findChild<QCheckBox *>("taskMilestone")->setChecked(true);
            auto *apply = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            apply->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(!dialog->findChild<QLabel *>("taskError")->text().isEmpty());
            QCOMPARE(doc->sessionRevision(), revision + 1);
            dialog->findChild<QDateEdit *>("taskEnd")->setDate(QDate(2026, 10, 31));
            dialog->findChild<QSpinBox *>("taskProgress")->setValue(45);
            const QString capture = qEnvironmentVariable("LINGYA_TASK_CAPTURE");
            if (!capture.isEmpty())
            {
                QTest::qWait(30);
                QVERIFY(dialog->grab().save(capture));
            }
            apply->click();
        });
    QCOMPARE(doc->sessionRevision(), revision + 2);
    QVERIFY(doc->project().tasks.first().milestone);
    QCOMPARE(doc->project().tasks.first().progress, 45);
    QCOMPARE(table->currentIndex().row(), 0);
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    bool badge = false;
    for (auto *item : view->scene()->items())
        if (item->data(MainWindow::kTaskBadgeRole).toString() == task)
            badge = true;
    QVERIFY(badge);
    commands->undo();
    QVERIFY(!doc->project().tasks.first().milestone);
    QCOMPARE(doc->project().tasks.first().progress, 0);
    commands->redo();
    const qint64 noOpRevision = doc->sessionRevision();
    runEditor(window, "editTaskProperties", "taskDialog", [](QDialog *dialog)
              { dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); });
    QCOMPARE(doc->sessionRevision(), noOpRevision);
    window.findChild<QAction *>("showGantt")->trigger();
    window.show();
    QTest::qWait(30);
    auto *gantt = window.findChild<GanttView *>();
    QVERIFY(gantt);
    for (auto *item : gantt->scene()->items())
        if (item->data(GanttView::kBarDataRole).toString() == task)
        {
            QVERIFY(item->isSelected()); // 首次从来源主题进入甘特也保留选中。
            QTest::mouseClick(gantt->viewport(), Qt::LeftButton, Qt::NoModifier,
                              gantt->mapFromScene(item->sceneBoundingRect().center()));
            break;
        }
    QCOMPARE(table->currentIndex().row(), 0);
    QCOMPARE(window.findChild<QTreeWidget *>("topicOutline")
                 ->currentItem()
                 ->data(0, Qt::UserRole)
                 .toString(),
             branch);
    QTemporaryDir files;
    const QString path = files.filePath("milestone.lingya");
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    const auto &saved = reopened.findChild<ProjectDocument *>()->project().tasks.first();
    QVERIFY(saved.milestone);
    QCOMPARE(saved.progress, 45);
    QCOMPARE(saved.title, QStringLiteral("已同步的任务名称"));
    const auto guardRevision = doc->sessionRevision();
    delete window.findChild<QAction *>("linkSelectedTask");
    delete window.findChild<QAction *>("addReviewCard");
    delete window.findChild<QPushButton *>("locateTaskSource");
    doc->notifyChanged();
    QCOMPARE(doc->sessionRevision(), guardRevision);

    MainWindow scrollWindow;
    Project scrolling = canvasProject(1, 0);
    const auto &scrollTree = std::get<TreeSheet>(scrolling.sheets.first());
    for (int i = 0; i < 60; ++i)
    {
        Task row;
        row.id = canvasId(QStringLiteral("scroll-task-%1").arg(i));
        row.title = i == 0 ? scrollTree.nodes.value(scrollTree.rootId).title
                           : QStringLiteral("独立任务%1").arg(i);
        if (i == 0)
            row.source = TaskSource{scrollTree.id, scrollTree.rootId};
        scrolling.tasks.append(row);
    }
    loadEditorFixture(scrollWindow, scrolling);
    scrollWindow.show();
    scrollWindow.findChild<QWidget *>("taskDock")->show();
    QTest::qWait(30);
    auto *scrollTable = scrollWindow.findChild<QTableView *>("taskTable");
    scrollTable->setCurrentIndex(scrollTable->model()->index(0, 0));
    auto *bar = scrollTable->verticalScrollBar();
    QVERIFY(bar->maximum() > 10);
    bar->setValue(10);
    QVERIFY(scrollWindow.renameRootTo(QStringLiteral("刷新后不抢滚动位置")));
    QCOMPARE(bar->value(), 10);
}

void TstUi::offlineReviewGradesAndSourceChanges()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const ID branch = canvasId("branch-0");
    chooseTopic(window, branch);
    window.findChild<QAction *>("addReviewCard")->trigger();
    QCOMPARE(doc->project().cards.size(), 1);
    const ID card = doc->project().cards.first().id;
    const qint64 revision = doc->sessionRevision();
    runEditor(window, "showReviewCards", "reviewCardsDialog",
              [&](QDialog *dialog)
              {
                  auto *page = dialog->findChild<ReviewPage *>();
                  QVERIFY(page);
                  dialog->findChild<QPushButton *>("startReview")->click();
                  QCOMPARE(page->totalCount(), 1);
                  const QString capture = qEnvironmentVariable("LINGYA_REVIEW_CAPTURE");
                  if (!capture.isEmpty())
                  {
                      QTest::qWait(30);
                      QVERIFY(dialog->grab().save(capture));
                  }
                  page->findChild<QPushButton *>("reviewReveal")->click();
                  auto *scroll = dialog->findChild<QScrollArea *>("reviewScroll");
                  QVERIFY(scroll && scroll->widget() == page);
                  scroll->setFixedHeight(150);
                  QTest::qWait(20);
                  QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
                  scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
                  auto *grade = page->findChild<QPushButton *>("reviewAgain");
                  QVERIFY(scroll->viewport()->rect().intersects(
                      QRect(grade->mapTo(scroll->viewport(), QPoint()), grade->size())));
                  page->findChild<QPushButton *>("reviewAgain")->click();
                  QCOMPARE(doc->sessionRevision(), revision + 1);
                  QVERIFY(!page->isFinished());
                  page->findChild<QPushButton *>("reviewReveal")->click();
                  page->findChild<QPushButton *>("reviewMastered")->click();
                  QCOMPARE(doc->project().cards.first().status, QStringLiteral("mastered"));
                  QVERIFY(doc->project().cards.first().lastReviewedAt.has_value());
                  QVERIFY(page->isFinished());
              });
    QCOMPARE(doc->sessionRevision(), revision + 2);
    commands->undo();
    QVERIFY(doc->project().cards.isEmpty());
    commands->redo();
    QCOMPARE(doc->project().cards.first().status, QStringLiteral("mastered"));
    const ID sheet = doc->project().activeSheetId;
    QVERIFY(std::holds_alternative<bool>(
        TaskCommands(commands, doc).renameNode(sheet, branch, QStringLiteral("源内容有变化"))));
    QCOMPARE(ReviewService::detectSourceState(doc->project().cards.first(), doc->project()),
             QStringLiteral("changed"));
    runEditor(window, "showReviewCards", "reviewCardsDialog",
              [&](QDialog *dialog)
              {
                  auto *page = dialog->findChild<ReviewPage *>();
                  QCOMPARE(page->totalCount(), 0);
                  dialog->findChild<QPushButton *>("refreshReviewCard")->click();
                  QCOMPARE(doc->project().cards.first().id, card);
                  QCOMPARE(doc->project().cards.first().front, QStringLiteral("源内容有变化"));
                  QCOMPARE(doc->project().cards.first().status, QStringLiteral("mastered"));
                  dialog->findChild<QPushButton *>("startReview")->click();
                  QCOMPARE(page->totalCount(), 1);
              });
    QTemporaryDir files;
    const QString path = files.filePath("review.lingya");
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    QCOMPARE(reopened.findChild<ProjectDocument *>()->project().cards.first().status,
             QStringLiteral("mastered"));
}

void TstUi::offlineReviewPicksTopics_data()
{
    QTest::addColumn<bool>("reviewing");
    QTest::newRow("keep-current-card") << true;
    QTest::newRow("start-new-cards") << false;
}

void TstUi::offlineReviewPicksTopics()
{
    QFETCH(bool, reviewing);
    MainWindow window;
    Project project = canvasProject(2, 1);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.name = QStringLiteral("课程提纲");
    const ID sheetId = tree.id, rootId = tree.rootId;
    const ID duplicate = canvasId("branch-0"), target = canvasId("branch-1"),
             empty = canvasId("leaf-1-0");
    auto previous = ReviewService::createCard(project, sheetId, duplicate);
    QVERIFY(previous);
    previous->status = QStringLiteral("mastered");
    project.cards.append(*previous);
    auto extra = ProjectFactory::createFishbone(QStringLiteral("错题分析"));
    auto &fishbone = std::get<TreeSheet>(extra.sheets.first());
    fishbone.name = QStringLiteral("错题分析");
    const ID fishRoot = fishbone.rootId, fishId = fishbone.id;
    fishbone.nodes[fishRoot].note = QStringLiteral("先找到问题根因");
    project.sheets.append(extra.sheets.first());
    project.sheets.append(
        ProjectFactory::createFlowchart(QStringLiteral("流程示例")).sheets.first());
    loadEditorFixture(window, project);
    window.show();
    auto *doc = window.findChild<ProjectDocument *>();
    auto *history = window.findChild<CommandService *>();
    const auto revision = doc->sessionRevision();

    runEditor(
        window, "showReviewCards", "reviewCardsDialog",
        [&](QDialog *review)
        {
            auto *page = review->findChild<ReviewPage *>();
            auto *filter = review->findChild<QComboBox *>("reviewStatusFilter");
            auto *pick = review->findChild<QPushButton *>("pickReviewTopics");
            auto *cards = review->findChild<QListWidget *>("reviewCards");
            QVERIFY(page && filter && pick && cards);
            auto *answer = page->findChild<QLabel *>("reviewBack");
            QVERIFY(answer);
            auto *modes = review->findChild<QTabWidget *>("reviewModeTabs");
            QVERIFY(modes);
            if (reviewing)
            {
                QCOMPARE(page->totalCount(), 1);
                modes->setCurrentIndex(1);
                QTest::mouseClick(page->findChild<QPushButton *>("reviewReveal"), Qt::LeftButton);
                QVERIFY(answer->isVisible());
                modes->setCurrentIndex(0);
            }
            else
            {
                filter->setCurrentIndex(filter->findData(QStringLiteral("mastered")));
                QVERIFY(page->isFinished());
            }

            const auto selectTopics = [&](bool confirm)
            {
                QTimer::singleShot(
                    0, review,
                    [&, confirm]
                    {
                        auto *chooser = review->findChild<QDialog *>("pickReviewTopicsDialog");
                        QVERIFY(chooser && chooser->isVisible());
                        const auto close = qScopeGuard(
                            [chooser]
                            {
                                if (chooser->isVisible())
                                    chooser->reject();
                            });
                        auto *topics = chooser->findChild<QTreeWidget *>("reviewTopicTree");
                        auto *add = chooser->findChild<QPushButton *>("confirmReviewTopics");
                        auto *selected = chooser->findChild<QLabel *>("reviewTopicSelectionCount");
                        auto *query = chooser->findChild<QLineEdit *>("reviewTopicSearch");
                        auto *batch =
                            chooser->findChild<QPushButton *>("selectMatchingReviewTopics");
                        QVERIFY(topics && selected && add && !add->isEnabled() && query && batch);
                        QCOMPARE(selected->text(), QStringLiteral("已选 0 个主题"));
                        QCOMPARE(topics->topLevelItemCount(), 2);
                        auto *outline = topics->topLevelItem(0);
                        QCOMPARE(outline->text(0), QStringLiteral("课程提纲"));
                        QVERIFY(outline->isExpanded());
                        auto *root = outline->child(0);
                        QVERIFY(root && root->isExpanded());
                        QCOMPARE(root->data(0, Qt::UserRole).toString(), rootId);
                        auto *existingRow = root->child(0);
                        auto *targetRow = root->child(1);
                        QCOMPARE(existingRow->data(0, Qt::UserRole).toString(), duplicate);
                        QCOMPARE(existingRow->text(1), QStringLiteral("已加入"));
                        QVERIFY(!(existingRow->flags() & Qt::ItemIsUserCheckable));
                        QCOMPARE(targetRow->data(0, Qt::UserRole).toString(), target);
                        auto *emptyRow = targetRow->child(0);
                        QCOMPARE(emptyRow->data(0, Qt::UserRole).toString(), empty);
                        QCOMPARE(emptyRow->text(1), QStringLiteral("缺少答案"));
                        QVERIFY(!(emptyRow->flags() & Qt::ItemIsUserCheckable));
                        auto *otherSheet = topics->topLevelItem(1);
                        QCOMPARE(otherSheet->text(0), QStringLiteral("错题分析"));
                        QVERIFY(!otherSheet->isExpanded());

                        const auto clickCheckBox = [topics](QTreeWidgetItem *row)
                        {
                            topics->scrollToItem(row);
                            QStyleOptionViewItem option;
                            option.initFrom(topics->viewport());
                            option.rect = topics->visualItemRect(row);
                            option.features = QStyleOptionViewItem::HasCheckIndicator;
                            option.checkState = row->checkState(0);
                            const QRect indicator = topics->style()->subElementRect(
                                QStyle::SE_ItemViewItemCheckIndicator, &option, topics->viewport());
                            QVERIFY(topics->viewport()->rect().contains(indicator.center()));
                            QTest::mouseClick(topics->viewport(), Qt::LeftButton, Qt::NoModifier,
                                              indicator.center());
                            QCOMPARE(row->checkState(0), Qt::Checked);
                        };
                        query->setText(QStringLiteral("任务2-1"));
                        QVERIFY(!emptyRow->isHidden() && !targetRow->isHidden() &&
                                targetRow->isExpanded());
                        QVERIFY(existingRow->isHidden() && !batch->isEnabled() &&
                                !add->isEnabled());
                        query->setText(QStringLiteral("阶段"));
                        QVERIFY(batch->isEnabled());
                        if (reviewing)
                            QTest::mouseClick(batch, Qt::LeftButton);
                        else
                            clickCheckBox(targetRow);
                        QCOMPARE(targetRow->checkState(0), Qt::Checked);
                        QCOMPARE(root->checkState(0), Qt::Unchecked);
                        QVERIFY(!existingRow->data(0, Qt::CheckStateRole).isValid());
                        QVERIFY(!batch->isEnabled());
                        QCOMPARE(selected->text(), QStringLiteral("匹配 2 个主题 · 已选 1 个主题"));
                        QVERIFY(selected->isVisibleTo(chooser));
                        QTRY_VERIFY(selected->contentsRect().width() >=
                                    selected->fontMetrics().horizontalAdvance(selected->text()));
                        const QString captures = qEnvironmentVariable("LINGYA_H065_CAPTURE_DIR");
                        if (confirm && reviewing && !captures.isEmpty())
                        {
                            QVERIFY(QDir().mkpath(captures));
                            QVERIFY(chooser->grab().save(
                                QDir(captures).filePath(QStringLiteral("复习选题.png"))));
                        }
                        query->setText(QStringLiteral("没有这个主题"));
                        QVERIFY(outline->isHidden() && otherSheet->isHidden() &&
                                !batch->isEnabled());
                        QCOMPARE(selected->text(), QStringLiteral("匹配 0 个主题 · 已选 1 个主题"));
                        QVERIFY(add->isEnabled());
                        query->setText(otherSheet->text(0));
                        QVERIFY(otherSheet->isExpanded() && !otherSheet->child(0)->isHidden());
                        QTest::mouseClick(batch, Qt::LeftButton);
                        QCOMPARE(otherSheet->child(0)->checkState(0), Qt::Checked);
                        query->clear();
                        QVERIFY(!targetRow->isExpanded() && !otherSheet->isExpanded());
                        QVERIFY(add->isEnabled());
                        QCOMPARE(selected->text(), QStringLiteral("已选 2 个主题"));
                        if (!confirm)
                        {
                            QTest::mouseClick(batch, Qt::LeftButton);
                            QCOMPARE(root->checkState(0), Qt::Checked);
                            QVERIFY(!batch->isEnabled());
                        }
                        const auto capture = qEnvironmentVariable("LINGYA_REVIEW_TOPIC_CAPTURE");
                        if (confirm && reviewing && !capture.isEmpty())
                            QVERIFY(chooser->grab().save(capture));
                        if (confirm)
                            QTest::mouseClick(add, Qt::LeftButton);
                        else
                            QTest::mouseClick(chooser->findChild<QDialogButtonBox *>()->button(
                                                  QDialogButtonBox::Cancel),
                                              Qt::LeftButton);
                    });
                QTest::mouseClick(pick, Qt::LeftButton);
            };

            selectTopics(false);
            QCOMPARE(doc->sessionRevision(), revision);
            QCOMPARE(doc->project().cards.size(), 1);
            selectTopics(true);
            QCOMPARE(doc->sessionRevision(), revision + 1);
            QCOMPARE(doc->project().cards.size(), 3);
            QCOMPARE(doc->project().activeSheetId, sheetId);
            const auto &added = doc->project().cards;
            QCOMPARE(added.at(1).nodeId, target);
            QCOMPARE(added.at(1).back, QStringLiteral("任务2-1"));
            QCOMPARE(added.at(2).nodeId, fishRoot);
            QCOMPARE(added.at(2).sheetId, fishId);
            QCOMPARE(added.at(2).back, QStringLiteral("先找到问题根因"));
            if (reviewing)
            {
                QCOMPARE(cards->count(), 3);
                QCOMPARE(page->totalCount(), 1);
                modes->setCurrentIndex(1);
                QVERIFY(answer->isVisible());
                modes->setCurrentIndex(0);
                QTest::mouseClick(review->findChild<QPushButton *>("startReview"), Qt::LeftButton);
                QCOMPARE(page->totalCount(), 3);
            }
            else
            {
                QCOMPARE(filter->currentData().toString(), QStringLiteral("new"));
                QCOMPARE(cards->count(), 2);
                QCOMPARE(page->totalCount(), 2);
                QVERIFY(!answer->isVisible());
            }
        });

    history->undo();
    QCOMPARE(doc->project().cards.size(), 1);
    QVERIFY(!history->canUndo());
    history->redo();
    QCOMPARE(doc->project().cards.size(), 3);
    QTemporaryDir files;
    const auto path = files.filePath(QStringLiteral("批量复习.lingya"));
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    QCOMPARE(ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()),
             ProjectJson::toJson(doc->project()));
}

void TstUi::offlineCheckLocatesAndRefreshes()
{
    MainWindow window;
    Project project = canvasProject(2, 0);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const ID target = canvasId("branch-0"), firstSheet = tree.id;
    tree.nodes[target].title = QStringLiteral("   "); // 合法长度但未命名，C01按trimmed检查。
    Task linked;
    linked.id = canvasId("issue-linked-task");
    linked.title = tree.nodes.value(tree.rootId).title;
    linked.source = TaskSource{tree.id, tree.rootId};
    project.tasks.append(linked);
    Task standalone;
    standalone.id = canvasId("issue-independent-task");
    standalone.title = QStringLiteral("独立任务");
    project.tasks.append(standalone);
    const auto second = ProjectFactory::createFlowchart(QStringLiteral("第二表")).sheets.first();
    project.sheets.append(second);
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *sheets = window.findChild<QComboBox *>("sheetSelector");
    sheets->setCurrentIndex(1);
    auto *panel = window.findChild<IssuePanel *>();
    QVERIFY(panel && panel->issues().isEmpty()); // 隐藏时延后检查。
    window.show();
    window.findChild<QAction *>("checkProject")->trigger();
    QVERIFY(panel);
    bool found = false;
    for (const auto &issue : panel->issues())
        if (issue.targetId == target && issue.ruleId == "C01")
            found = true;
    QVERIFY(found);
    const qint64 revision = doc->sessionRevision();
    panel->locateRequested(firstSheet, target);
    QCOMPARE(doc->project().activeSheetId, firstSheet);
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(window.findChild<QTreeWidget *>("topicOutline")
                 ->currentItem()
                 ->data(0, Qt::UserRole)
                 .toString(),
             target);
    QVERIFY(std::holds_alternative<bool>(
        TaskCommands(window.findChild<CommandService *>(), doc)
            .renameNode(firstSheet, target, QStringLiteral("已修正主题"))));
    for (const auto &issue : panel->issues())
        QVERIFY(issue.targetId != target || issue.ruleId != "C01");
    window.findChild<CommandService *>()->undo();
    found = false;
    for (const auto &issue : panel->issues())
        if (issue.targetId == target && issue.ruleId == "C01")
            found = true;
    QVERIFY(found);
    auto *issueDock = window.findChild<QWidget *>("issueDock");
    issueDock->hide();
    QVERIFY(std::holds_alternative<bool>(
        TaskCommands(window.findChild<CommandService *>(), doc)
            .renameNode(firstSheet, target, QStringLiteral("隐藏时修改"))));
    found = false;
    for (const auto &issue : panel->issues())
        if (issue.targetId == target && issue.ruleId == "C01")
            found = true;
    QVERIFY(found); // 隐藏期间保留上次结果；重新显示时再刷新。
    issueDock->show();
    QTest::qWait(20);
    for (const auto &issue : panel->issues())
        QVERIFY(issue.targetId != target || issue.ruleId != "C01");
    const auto locateRevision = doc->sessionRevision();
    panel->locateRequested(firstSheet, linked.id);
    auto *stack = qobject_cast<QStackedWidget *>(window.centralWidget());
    QVERIFY(qobject_cast<GanttView *>(stack->currentWidget()));
    QVERIFY(window.statusBar()->currentMessage().startsWith(QStringLiteral("甘特图")));
    QCOMPARE(doc->project().activeSheetId, firstSheet);
    panel->locateRequested({}, standalone.id);
    QVERIFY(qobject_cast<GanttView *>(stack->currentWidget()));
    QCOMPARE(doc->sessionRevision(), locateRevision);
    QVERIFY(!window.findChild<QPushButton *>("locateTaskSource")->isEnabled());
}

void TstUi::ganttSheetFilterKeepsProjectAndHistory()
{
    MainWindow window;
    Project project = deletionProject();
    const ID firstSheet = project.activeSheetId;
    std::get<TreeSheet>(project.sheets.first()).name = QStringLiteral("来源树图");
    Sheet other = ProjectFactory::createMindmap(QStringLiteral("另一树图")).sheets.first();
    std::get<TreeSheet>(other).name = QStringLiteral("另一来源");
    const auto &otherTree = std::get<TreeSheet>(other);
    const ID otherSheet = otherTree.id;
    Task task;
    task.id = canvasId("other-sheet-task");
    task.title = otherTree.nodes.value(otherTree.rootId).title;
    task.source = TaskSource{otherSheet, otherTree.rootId};
    task.startDate = QDate(2026, 10, 31);
    task.endDate = QDate(2026, 11, 2);
    project.tasks.append(task);
    project.sheets.append(other);
    Sheet empty = ProjectFactory::createMindmap(QStringLiteral("无任务树图")).sheets.first();
    auto &emptyTree = std::get<TreeSheet>(empty);
    emptyTree.name = QStringLiteral("无任务来源");
    const ID emptySheet = emptyTree.id;
    project.sheets.append(empty);
    Sheet gantt = ProjectFactory::createGantt(QStringLiteral("筛选视图")).sheets.first();
    auto &ganttSheet = std::get<GanttSheet>(gantt);
    const ID ganttId = ganttSheet.id;
    ganttSheet.name = QStringLiteral("限定来源甘特");
    ganttSheet.filter.sourceSheetId = firstSheet;
    ganttSheet.filter.includeStandalone = false;
    project.sheets.append(gantt);
    project.activeSheetId = ganttId;
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<GanttView *>();
    QVERIFY(view);
    QCOMPARE(view->tasks().size(), 1);
    QCOMPARE(view->tasks().first().id, project.tasks.first().id);
    QCOMPARE(doc->project().tasks.size(), 3);
    QVERIFY(!commands->canUndo());
    QVERIFY(!doc->isModified());
    const auto revision = doc->sessionRevision();
    window.findChild<QAction *>("showGantt")->trigger();
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(view->tasks().size(), 1);
    const auto result = commands->applyEdit(QStringLiteral("测试已有筛选字段"),
                                            [ganttId, otherSheet](Project &p)
                                            {
                                                for (auto &sheet : p.sheets)
                                                    if (auto *g = std::get_if<GanttSheet>(&sheet);
                                                        g && g->id == ganttId)
                                                    {
                                                        g->filter.sourceSheetId = otherSheet;
                                                        g->filter.includeStandalone = true;
                                                    }
                                            });
    QVERIFY(std::holds_alternative<bool>(result));
    QCOMPARE(view->tasks().size(), 2);
    bool foundOther = false;
    for (const auto &visible : view->tasks())
        foundOther |= visible.id == task.id;
    QVERIFY(foundOther);
    commands->undo();
    QCOMPARE(view->tasks().size(), 1);
    QVERIFY(std::holds_alternative<bool>(commands->applyEdit(
        QStringLiteral("测试空筛选"),
        [ganttId, emptySheet](Project &p)
        {
            for (auto &sheet : p.sheets)
                if (auto *g = std::get_if<GanttSheet>(&sheet); g && g->id == ganttId)
                {
                    g->filter.sourceSheetId = emptySheet;
                    g->filter.includeStandalone = false;
                }
        })));
    QVERIFY(view->tasks().isEmpty());
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("当前筛选无任务")));
    QCOMPARE(doc->project().tasks.size(), 3);
    commands->undo();
    QCOMPARE(view->tasks().size(), 1);
    const QString fixture = qEnvironmentVariable("LINGYA_GANTT_FIXTURE");
    if (!fixture.isEmpty())
    {
        QVERIFY(!QFile::exists(fixture));
        QVERIFY(std::holds_alternative<qint64>(FileService::save(fixture, doc->project())));
        QVERIFY(std::holds_alternative<Project>(FileService::load(fixture)));
    }
    QTemporaryDir files;
    const QString path = files.filePath(QStringLiteral("甘特筛选.lingya"));
    QVERIFY(window.saveProjectTo(path));
    MainWindow reopened;
    QVERIFY(reopened.openFile(path));
    QCOMPARE(reopened.findChild<GanttView *>()->tasks().size(), 1);
    QCOMPARE(reopened.findChild<ProjectDocument *>()->project().tasks.size(), 3);

    const auto savedProject = ProjectJson::toJson(doc->project());
    const auto locateRevision = doc->sessionRevision();
    const bool undoAvailable = commands->canUndo();
    auto *issues = window.findChild<IssuePanel *>();
    QVERIFY(issues);
    const auto taskHighlighted = [view](const ID &id)
    {
        for (auto *item : view->scene()->selectedItems())
            if (item->data(GanttView::kBarDataRole).toString() == id)
                return true;
        return false;
    };
    issues->locateRequested(firstSheet, project.tasks.first().id);
    QCOMPARE(view->tasks().size(), 1); // 定位本已可见的任务不应展开其他来源。
    QVERIFY(taskHighlighted(project.tasks.first().id));
    window.findChild<QAction *>("showGantt")->trigger();
    QVERIFY(taskHighlighted(project.tasks.first().id)); // 显式重开仍保留时间轴选中。
    const QString selectionCapture = qEnvironmentVariable("LINGYA_GANTT_SELECTION_CAPTURE");
    if (!selectionCapture.isEmpty())
    {
        window.resize(900, 620);
        window.show();
        QTest::qWait(30);
        QVERIFY(taskHighlighted(project.tasks.first().id));
        QVERIFY(window.grab().save(selectionCapture));
    }
    QCOMPARE(doc->sessionRevision(), locateRevision);
    QCOMPARE(ProjectJson::toJson(doc->project()), savedProject);
    issues->locateRequested(otherSheet, task.id);
    QVERIFY(view->rowForTask(task.id) >= 0);
    QCOMPARE(view->tasks().size(), 3);
    issues->locateRequested(otherSheet, task.id); // 全量态下再次定位筛选外任务。
    QCOMPARE(view->tasks().size(), 3);
    QVERIFY(view->rowForTask(task.id) >= 0);
    QCOMPARE(doc->project().activeSheetId, ganttId);
    QCOMPARE(doc->sessionRevision(), locateRevision);
    QCOMPARE(ProjectJson::toJson(doc->project()), savedProject);
    QCOMPARE(commands->canUndo(), undoAvailable);
    QVERIFY(!doc->isModified());
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("已临时显示全部任务")));
    QCOMPARE(window.findChild<QTableView *>("taskTable")->currentIndex().row(), 2);
    Task changed = task;
    changed.progress = 25;
    QVERIFY(std::holds_alternative<bool>(TaskCommands(commands, doc).updateTask(changed)));
    QCOMPARE(view->tasks().size(), 3); // 修正问题后刷新仍保留定位上下文。
    commands->undo();
    QCOMPARE(view->tasks().size(), 3);
    window.findChild<QAction *>("showGantt")->trigger();
    QCOMPARE(view->tasks().size(), 1);
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("已临时显示全部任务")));
    QVERIFY(!taskHighlighted(task.id)); // 筛选外目标仍只在全工程任务表保留选择。
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    auto *table = window.findChild<QTableView *>("taskTable");
    QCOMPARE(table->currentIndex().row(), 2); // 全工程任务表保留编辑上下文。
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("甘特暂不显示")));
    auto *showAll = window.findChild<QPushButton *>("showAllGanttTasks");
    auto *restoreFilter = window.findChild<QPushButton *>("restoreGanttFilter");
    QVERIFY(showAll);
    QVERIFY(restoreFilter);
    QVERIFY(showAll->isEnabled());
    QVERIFY(!restoreFilter->isEnabled());
    const auto filterSnapshot = ProjectJson::toJson(doc->project());
    const auto filterRevision = doc->sessionRevision();
    const bool filterDirty = doc->isModified();
    const bool filterUndo = commands->canUndo();
    const bool filterRedo = commands->canRedo();
    window.resize(900, 620);
    window.show();
    QTest::qWait(30);
    const int previousScale = view->pixelsPerDay();
    view->setPixelsPerDay(120);
    view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->minimum());
    showAll->click();
    QCOMPARE(view->tasks().size(), 3);
    QVERIFY(taskHighlighted(task.id));
    QCOMPARE(table->currentIndex().row(), 2);
    QVERIFY(!showAll->isEnabled());
    QVERIFY(restoreFilter->isEnabled());
    bool targetInViewport = false;
    for (auto *item : view->scene()->items())
        if (item->data(GanttView::kBarDataRole).toString() == task.id)
            targetInViewport |= view->viewport()->rect().contains(
                view->mapFromScene(item->sceneBoundingRect().center()));
    QVERIFY(targetInViewport); // 直接入口同时滚动到原先被筛选隐藏的任务。
    table->clearSelection();
    QVERIFY(!showAll->isEnabled());
    QVERIFY(restoreFilter->isEnabled()); // 没有选中任务也能退出临时全量。
    restoreFilter->click();
    QCOMPARE(view->tasks().size(), 1);
    QVERIFY(!showAll->isEnabled());
    QVERIFY(!restoreFilter->isEnabled());
    table->setCurrentIndex(table->model()->index(2, 0));
    showAll->click();
    restoreFilter->click();
    QCOMPARE(view->tasks().size(), 1);
    QVERIFY(!taskHighlighted(task.id));
    QCOMPARE(table->currentIndex().row(), 2); // 恢复筛选不丢全工程任务表选择。
    QVERIFY(showAll->isEnabled());
    QVERIFY(!restoreFilter->isEnabled());
    QCOMPARE(ProjectJson::toJson(doc->project()), filterSnapshot);
    QCOMPARE(doc->sessionRevision(), filterRevision);
    QCOMPARE(doc->isModified(), filterDirty);
    QCOMPARE(commands->canUndo(), filterUndo);
    QCOMPARE(commands->canRedo(), filterRedo);
    view->setPixelsPerDay(previousScale);
    const QString capture = qEnvironmentVariable("LINGYA_GANTT_FEEDBACK_CAPTURE");
    for (const int width : {900, 800})
    {
        window.resize(width, 620);
        window.show();
        QTest::qWait(30);
        QCOMPARE(window.width(), width);
        const auto *bar = window.statusBar();
        const qreal measured = QFontMetricsF(bar->font()).horizontalAdvance(bar->currentMessage());
        const int available = bar->width() - 20;
        const QString diagnostic =
            QStringLiteral("窗口%1px；文本%2px，可用%3px；字体%4；逻辑DPI%5；提示：%6")
                .arg(width)
                .arg(measured, 0, 'f', 1)
                .arg(available)
                .arg(bar->font().toString())
                .arg(bar->logicalDpiX())
                .arg(bar->currentMessage());
        QVERIFY2(measured < available, qPrintable(diagnostic));
        qInfo().noquote() << diagnostic;
        if (!capture.isEmpty())
            QVERIFY(
                window.grab().save(width == 900 ? capture : capture + QStringLiteral("-800.png")));
    }
    table->setCurrentIndex(table->model()->index(0, 0));
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    QVERIFY(!showAll->isEnabled());
    QVERIFY(!restoreFilter->isEnabled());
    QVERIFY(taskHighlighted(project.tasks.first().id));
    const auto clearSnapshot = ProjectJson::toJson(doc->project());
    const auto clearRevision = doc->sessionRevision();
    const bool clearDirty = doc->isModified();
    table->clearSelection();
    QVERIFY(!table->selectionModel()->hasSelection());
    QVERIFY(!table->currentIndex().isValid());
    QVERIFY(view->scene()->selectedItems().isEmpty());
    QVERIFY(!window.findChild<QPushButton *>("locateTaskSource")->isEnabled());
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    QVERIFY(!showAll->isEnabled());
    QVERIFY(!restoreFilter->isEnabled());
    QCOMPARE(ProjectJson::toJson(doc->project()), clearSnapshot);
    QCOMPARE(doc->sessionRevision(), clearRevision);
    QCOMPARE(doc->isModified(), clearDirty);
    table->setCurrentIndex(table->model()->index(2, 0));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    table->setCurrentIndex({});
    QVERIFY(!table->selectionModel()->hasSelection());
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    issues->locateRequested(otherSheet, task.id);
    QCOMPARE(view->tasks().size(), 3);
    QVERIFY(window.statusBar()->currentMessage().contains(
        QStringLiteral("已临时显示全部任务 · 点“恢复工作表筛选”还原")));
    QVERIFY(!showAll->isEnabled());
    QVERIFY(restoreFilter->isEnabled());
    for (const int width : {900, 800})
    {
        window.resize(width, 620);
        QTest::qWait(30);
        QCOMPARE(window.width(), width);
        const auto *bar = window.statusBar();
        const qreal measured = QFontMetricsF(bar->font()).horizontalAdvance(bar->currentMessage());
        const int available = bar->width() - 20;
        const QString diagnostic =
            QStringLiteral("窗口%1px；文本%2px，可用%3px；字体%4；逻辑DPI%5；提示：%6")
                .arg(width)
                .arg(measured, 0, 'f', 1)
                .arg(available)
                .arg(bar->font().toString())
                .arg(bar->logicalDpiX())
                .arg(bar->currentMessage());
        QVERIFY2(measured < available, qPrintable(diagnostic));
        qInfo().noquote() << diagnostic;
        if (!capture.isEmpty())
            QVERIFY(
                window.grab().save(capture + (width == 900 ? QStringLiteral("-临时全量.png")
                                                           : QStringLiteral("-临时全量-800.png"))));
    }
    const auto beforeInside = ProjectJson::toJson(doc->project());
    const auto insideRevision = doc->sessionRevision();
    issues->locateRequested(firstSheet, project.tasks.first().id);
    QCOMPARE(view->tasks().size(), 1); // 从临时全量转向筛选内任务也恢复原筛选。
    QCOMPARE(ProjectJson::toJson(doc->project()), beforeInside);
    QCOMPARE(doc->sessionRevision(), insideRevision);
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("已临时显示全部任务")));
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("所选任务在筛选外")));
    const ID standaloneId = doc->project().tasks.at(1).id;
    QVERIFY(!doc->project().tasks.at(1).source.has_value());
    issues->locateRequested({}, standaloneId);
    QVERIFY(view->rowForTask(standaloneId) >= 0);
    const auto switchRevision = doc->sessionRevision();
    auto *selector = window.findChild<QComboBox *>("sheetSelector");
    selector->setCurrentIndex(selector->findData(firstSheet));
    selector->setCurrentIndex(selector->findData(ganttId));
    QCOMPARE(view->tasks().size(), 1);
    QCOMPARE(doc->sessionRevision(), switchRevision);
    QVERIFY(showAll->isEnabled()); // 切表只结束临时全量，任务表保留筛选外选择。
    QVERIFY(!restoreFilter->isEnabled());
    issues->locateRequested({}, standaloneId);
    QCOMPARE(view->tasks().size(), 3);
    doc->setClean(); // 本用例已保存，换会话只验证临时状态清理。
    QVERIFY(window.openFile(path));
    QCOMPARE(view->tasks().size(), 1); // 新会话不能沿用临时定位模式。
    QVERIFY(showAll->isEnabled());     // 同一工程重开后既有任务ID仍有效，继续按原筛选判定。
    QVERIFY(!restoreFilter->isEnabled());
}

void TstUi::ganttClickKeepsPageDuringDrag()
{
    MainWindow window;
    Project project = canvasProject(2, 1);
    const ID sourceSheet = project.activeSheetId;
    Task task;
    task.id = canvasId("gantt-click-task");
    task.title = QStringLiteral("阶段1");
    task.source = TaskSource{sourceSheet, canvasId("branch-0")};
    task.startDate = QDate(2026, 10, 31);
    task.endDate = QDate(2026, 11, 2);
    project.tasks.append(task);
    const Sheet gantt = ProjectFactory::createGantt(QStringLiteral("任务视图")).sheets.first();
    const ID ganttId = std::get<GanttSheet>(gantt).id;
    project.sheets.append(gantt);
    project.activeSheetId = ganttId;
    loadEditorFixture(window, project);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *view = window.findChild<GanttView *>();
    auto *stack = qobject_cast<QStackedWidget *>(window.centralWidget());
    QCOMPARE(stack->currentWidget(), view);
    const auto revision = doc->sessionRevision();
    QPoint press;
    bool found = false;
    for (auto *item : view->scene()->items())
        if (item->data(GanttView::kBarDataRole).toString() == task.id)
        {
            press = view->mapFromScene(item->sceneBoundingRect().center());
            found = true;
            break;
        }
    QVERIFY(found);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, press);
    const ID sheetAtPress = doc->project().activeSheetId;
    QWidget *pageAtPress = stack->currentWidget();
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, press);
    QCOMPARE(sheetAtPress, ganttId);
    QCOMPARE(pageAtPress, view);
    QCOMPARE(doc->sessionRevision(), revision);
    auto *table = window.findChild<QTableView *>("taskTable");
    QCOMPARE(table->currentIndex().row(), 0);
    // 保持甘特表为活动表时真实拖动，松手一次命令；撤销后仍能留在原甘特表继续操作。
    const QPoint shifted = press + QPoint(view->pixelsPerDay(), 0);
    QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, press);
    QMouseEvent move(QEvent::MouseMove, shifted, view->viewport()->mapToGlobal(shifted),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &move);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, shifted);
    QCOMPARE(doc->project().activeSheetId, ganttId);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    QCOMPARE(doc->project().tasks.first().startDate.value(), QDate(2026, 11, 1));
    window.findChild<CommandService *>()->undo();
    QCOMPARE(doc->project().tasks.first().startDate.value(), QDate(2026, 10, 31));
    const auto locateRevision = doc->sessionRevision();
    auto *locate = window.findChild<QPushButton *>("locateTaskSource");
    QVERIFY(locate && locate->isEnabled());
    const QString capture = qEnvironmentVariable("LINGYA_GANTT_HOST_CAPTURE");
    if (!capture.isEmpty())
    {
        window.findChild<QWidget *>("taskDock")->show();
        QTest::qWait(30);
        QVERIFY(window.grab().save(capture));
    }
    locate->click();
    QCOMPARE(doc->project().activeSheetId, sourceSheet);
    QCOMPARE(doc->sessionRevision(), locateRevision);
    QCOMPARE(window.findChild<QTreeWidget *>("topicOutline")
                 ->currentItem()
                 ->data(0, Qt::UserRole)
                 .toString(),
             canvasId("branch-0"));
}

void TstUi::desktopChromeKeepsCommandsAndViewState()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    window.resize(1536, 960);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    auto *ribbon = window.findChild<QTabWidget *>("ribbonTabs");
    auto *properties = window.findChild<QTabWidget *>("propertyTabs");
    auto *add = window.findChild<QToolButton *>("chrome_addChildTopic");
    QVERIFY(add);
    QVERIFY(!add->icon().isNull());
    QCOMPARE(add->defaultAction(), window.findChild<QAction *>("addChildTopic"));
    QCOMPARE(add->text(), QStringLiteral("子主题"));
    const auto initial = ProjectJson::toJson(doc->project());
    const int beforeCount = std::get<TreeSheet>(doc->project().sheets.first()).nodes.size();
    const auto beforeRevision = doc->sessionRevision();
    QSignalSpy changed(doc, &ProjectDocument::changed);
    add->click();
    answerCanvasTitle(window, QStringLiteral("界面接线验证"));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(doc->sessionRevision(), beforeRevision + 1);
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.size(), beforeCount + 1);
    QCOMPARE(add->text(), QStringLiteral("子主题")); // 原动作更新后仍显示短标签。
    QVERIFY(window.findChild<QLabel *>("propertySelection")
                ->text()
                .contains(QStringLiteral("界面接线验证")));
    window.findChild<QToolButton *>("chrome_undoEdit")->click();
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    QVERIFY(!commands->canUndo());
    QVERIFY(commands->canRedo());
    const auto viewSnapshot = ProjectJson::toJson(doc->project());
    const auto viewRevision = doc->sessionRevision();
    const bool viewDirty = doc->isModified();
    changed.clear();
    auto *slider = window.findChild<QSlider *>("canvasZoomSlider");
    QVERIFY(slider);
    slider->setValue(150);
    QCOMPARE(view->transform().m11(), 1.5);
    properties->setCurrentIndex(1);
    ribbon->setCurrentIndex(2);
    window.findChild<QAction *>("toggleProperties")->trigger();
    window.findChild<QAction *>("toggleProperties")->trigger();
    QCOMPARE(changed.count(), 0);
    QCOMPARE(ProjectJson::toJson(doc->project()), viewSnapshot);
    QCOMPARE(doc->sessionRevision(), viewRevision);
    QCOMPARE(doc->isModified(), viewDirty);
    QVERIFY(!commands->canUndo());
    QVERIFY(commands->canRedo());
    doc->setClean();
}

void TstUi::desktopChromeModesAndResponsiveLayout()
{
    Project project = canvasProject(4, 2);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.nodes[tree.rootId].title = QStringLiteral("灵芽 · 产品规划");
    const QStringList titles{QStringLiteral("体验设计"), QStringLiteral("核心能力"),
                             QStringLiteral("学习与协作"), QStringLiteral("交付与验证")};
    for (int i = 0; i < titles.size(); ++i)
        tree.nodes[canvasId(QStringLiteral("branch-%1").arg(i))].title = titles.at(i);
    const ID treeId = tree.id;
    Sheet flow = ProjectFactory::createFlowchart(QStringLiteral("设计评审流程")).sheets.first();
    const ID flowId = std::get<FlowSheet>(flow).id;
    project.sheets.append(flow);
    Sheet fish = ProjectFactory::createMindmap(QStringLiteral("体验问题分析")).sheets.first();
    auto &fishTree = std::get<TreeSheet>(fish);
    fishTree.kind = "fishbone";
    const ID fishId = fishTree.id;
    project.sheets.append(fish);
    Sheet gantt = ProjectFactory::createGantt(QStringLiteral("设计交付计划")).sheets.first();
    const ID ganttId = std::get<GanttSheet>(gantt).id;
    project.sheets.append(gantt);
    Task task;
    task.id = canvasId("chrome-task");
    task.title = QStringLiteral("编辑器视觉交付");
    task.startDate = QDate(2026, 11, 7);
    task.endDate = QDate(2026, 11, 10);
    project.tasks.append(task);
    MainWindow window;
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const auto revision = doc->sessionRevision();
    auto *property = window.findChild<QDockWidget *>("propertyDock");
    auto *ribbon = window.findChild<QTabWidget *>("ribbonTabs");
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    const QString capture = qEnvironmentVariable("LINGYA_CHROME_CAPTURE_DIR");
    const auto save = [&window, &capture](const QString &name)
    {
        if (capture.isEmpty())
            return;
        QVERIFY(QDir().mkpath(capture));
        const QString path = QDir(capture).filePath(name + QStringLiteral(".png"));
        QVERIFY(!QFile::exists(path));
        QVERIFY(window.grab().save(path));
    };
    window.resize(1536, 960);
    window.show();
    QTest::qWait(40);
    QVERIFY(property->isVisible());
    QVERIFY(view->width() > window.width() / 2);
    QVERIFY(window.findChild<QComboBox *>("sheetSelector")->isVisible());
    window.findChild<QAction *>("fitTopic")->trigger();
    save(QStringLiteral("01-主编辑器-1536"));
    const int fullRibbonHeight = ribbon->height();
    auto *moreMenu = window.findChild<QToolButton *>("ribbonMore")->menu();
    auto *compactRibbon = ribbon->findChild<QAction *>("compactRibbon");
    QVERIFY(compactRibbon);
    QVERIFY(QMetaObject::invokeMethod(moreMenu, "aboutToShow", Qt::DirectConnection));
    QVERIFY(moreMenu->actions().contains(compactRibbon));
    compactRibbon->trigger();
    QTRY_VERIFY(ribbon->height() + 20 < fullRibbonHeight);
    QVERIFY(ribbon->currentWidget()->findChild<QLabel *>("ribbonGroupCaption")->isHidden());
    compactRibbon->trigger();
    QTRY_VERIFY(ribbon->height() >= fullRibbonHeight);
    window.resize(1366, 768);
    QTest::qWait(30);
    QVERIFY(property->isHidden());
    QVERIFY(view->width() > window.width() * 0.7);
    window.findChild<QAction *>("fitTopic")->trigger();
    save(QStringLiteral("02-主编辑器-1366"));
    window.resize(800, 620);
    QTest::qWait(30);
    QCOMPARE(window.width(), 800);
    QVERIFY(property->isHidden());
    QVERIFY(window.findChild<QWidget *>("canvasZoomControls")->isVisible());
    QVERIFY(window.findChild<QToolButton *>("ribbonMore")->isVisible());
    QVERIFY(ribbon->height() + 20 < fullRibbonHeight);
    QVERIFY(QMetaObject::invokeMethod(moreMenu, "aboutToShow", Qt::DirectConnection));
    auto *quickSave = window.findChild<QToolButton *>("chrome_saveProject");
    QVERIFY(quickSave && quickSave->isVisible());
    QCOMPARE(quickSave->defaultAction(), window.findChild<QAction *>("saveProject"));
    QVERIFY(!moreMenu->actions().contains(quickSave->defaultAction()));
    QVERIFY(!moreMenu->actions().contains(window.findChild<QAction *>("undoEdit")));
    QVERIFY(!moreMenu->actions().contains(compactRibbon));
    QVERIFY(window.findChild<QToolButton *>("chrome_undoEdit")->isVisible());
    QVERIFY(window.findChild<QToolButton *>("chrome_showSearch")->isVisible());
    auto *outlineDock = window.findChild<QDockWidget *>("outlineDock");
    auto *rail = window.findChild<QToolBar *>("editorNavigation");
    QVERIFY(outlineDock && rail && outlineDock->isHidden());
    QVERIFY(rail->actions().contains(outlineDock->toggleViewAction()));
    QVERIFY(rail->actions().contains(property->toggleViewAction()));
    outlineDock->toggleViewAction()->trigger();
    QVERIFY(outlineDock->isVisible());
    outlineDock->toggleViewAction()->trigger();
    QTRY_VERIFY(view->width() > window.width() * 0.85);
    auto *zoom = window.findChild<QWidget *>("canvasZoomControls");
    QCOMPARE(zoom->findChild<QToolButton *>("chrome_fitTopic")->toolButtonStyle(),
             Qt::ToolButtonTextBesideIcon);
    QVERIFY(view->width() >= 400);
    window.findChild<QAction *>("fitTopic")->trigger();
    save(QStringLiteral("03-主编辑器-800"));
    window.resize(1536, 960);
    QTest::qWait(30);
    QVERIFY(property->isVisible());
    auto *selector = window.findChild<QComboBox *>("sheetSelector");
    selector->setCurrentIndex(selector->findData(flowId));
    QCOMPARE(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("流程"));
    QCOMPARE(window.findChild<QLabel *>("workspaceMode")->text(), QStringLiteral("流程图"));
    QTest::qWait(20);
    save(QStringLiteral("04-流程图"));
    selector->setCurrentIndex(selector->findData(fishId));
    QCOMPARE(window.findChild<QLabel *>("workspaceMode")->text(), QStringLiteral("鱼骨图"));
    selector->setCurrentIndex(selector->findData(ganttId));
    QCOMPARE(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("任务"));
    QCOMPARE(window.findChild<QTabWidget *>("propertyTabs")->currentIndex(), 3);
    auto *ganttView = window.findChild<GanttView *>();
    QVERIFY(ganttView);
    QVERIFY(window.findChild<QDockWidget *>("outlineDock")->isHidden());
    QVERIFY(!window.findChild<QAction *>("fitTopic")->isEnabled());
    QVERIFY(!window.findChild<QAction *>("editTaskProperties")->isEnabled());
    window.findChild<QAction *>("toggleTasks")->trigger();
    window.findChild<QTableView *>("taskTable")
        ->setCurrentIndex(window.findChild<QTableView *>("taskTable")->model()->index(0, 0));
    QVERIFY(window.findChild<QAction *>("editTaskProperties")->isEnabled());
    auto *slider = window.findChild<QSlider *>("canvasZoomSlider");
    slider->setValue(48);
    QCOMPARE(ganttView->pixelsPerDay(), 48);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
    QTest::qWait(20);
    save(QStringLiteral("05-甘特图"));
    selector->setCurrentIndex(selector->findData(treeId));
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
    QVERIFY(window.findChild<QAction *>("editTaskProperties")
                ->isEnabled()); // 独立任务不受当前主题限制。
    doc->setClean();
}

void TstUi::inlineStyleKeepsUneditedValues_data()
{
    QTest::addColumn<QString>("family");
    QTest::newRow("normal") << QStringLiteral("Microsoft YaHei");
    QTest::newRow("explicit-empty") << QString();
    QTest::newRow("spaces") << QStringLiteral("  Microsoft YaHei  ");
}

void TstUi::inlineStyleKeepsUneditedValues()
{
    QFETCH(QString, family);
    Project fixture = canvasProject(2, 1);
    auto &tree = std::get<TreeSheet>(fixture.sheets.first());
    const ID root = tree.rootId;
    tree.nodes[root].style.fontFamily = family;
    tree.nodes[root].style.borderWidth = 0.1234567;
    MainWindow window;
    loadEditorFixture(window, fixture);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const auto initial = ProjectJson::toJson(doc->project());
    QSignalSpy changed(doc, &ProjectDocument::changed);
    QMetaObject::invokeMethod(window.findChild<QLineEdit *>("inlineFontFamily"), "editingFinished");
    QCOMPARE(changed.count(), 0);
    QVERIFY(!commands->canUndo());
    auto *size = window.findChild<QComboBox *>("inlineFontSize");
    size->setCurrentIndex(size->findData(20));
    QCOMPARE(changed.count(), 1);
    const auto styled = std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(root).style;
    QCOMPARE(styled.fontFamily.value(), family);
    QCOMPARE(styled.borderWidth.value(), 0.1234567);
    QCOMPARE(styled.fontSize.value(), 20);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    changed.clear();
    auto *fill = window.findChild<QComboBox *>("inlineFill");
    QVERIFY(fill && !fill->isEditable());
    QCOMPARE(fill->currentText(), QStringLiteral("继承工作表"));
    fill->setCurrentIndex(0);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    QVERIFY(window.findChild<QLabel *>("inlineStyleError")->text().isEmpty());
    window.findChild<QPushButton *>("resetInlineStyle")->click();
    const auto reset = std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(root).style;
    QVERIFY(!reset.fontFamily);
    QVERIFY(!reset.borderWidth);
    commands->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    doc->setClean();
}

void TstUi::inlineMetadataAndDraftIsolation()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    const ID root = std::get<TreeSheet>(doc->project().sheets.first()).rootId;
    auto *note = window.findChild<QPlainTextEdit *>("inlineNote");
    auto *link = window.findChild<QLineEdit *>("inlineLink");
    note->setPlainText(QStringLiteral("尚未提交的中文备注"));
    window.findChild<QToolButton *>("inlineIcon_idea")->click();
    QCOMPARE(note->toPlainText(), QStringLiteral("尚未提交的中文备注"));
    QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(root).note, QString());
    link->setText(QStringLiteral("file:///C:/private.txt"));
    const auto before = ProjectJson::toJson(doc->project());
    QSignalSpy changed(doc, &ProjectDocument::changed);
    window.findChild<QPushButton *>("applyInlineNotes")->click();
    QCOMPARE(changed.count(), 0);
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    QVERIFY(!window.findChild<QLabel *>("inlineNoteError")->text().isEmpty());
    link->setText(QStringLiteral("https://example.com/notes"));
    window.findChild<QPushButton *>("applyInlineNotes")->click();
    QCOMPARE(changed.count(), 1);
    auto node = std::get<TreeSheet>(doc->project().sheets.first()).nodes.value(root);
    QCOMPARE(node.note, QStringLiteral("尚未提交的中文备注"));
    QCOMPARE(node.iconId.value(), QStringLiteral("idea"));
    commands->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
    note->setPlainText(QStringLiteral("不应带到另一个主题"));
    chooseTopic(window, canvasId("branch-0"));
    QCOMPARE(note->toPlainText(), QString());
    doc->setClean();
}

void TstUi::homeNavigationKeepsEditorState()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    QVERIFY(window.renameRootTo(QStringLiteral("保留当前工程")));
    window.resize(1536, 960);
    window.show();
    QTest::qWait(30);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    const auto snapshot = ProjectJson::toJson(doc->project());
    const auto revision = doc->sessionRevision();
    const auto transform = view->transform();
    window.showHomePage();
    auto *home = window.findChild<HomePage *>();
    QVERIFY(home->isVisible());
    auto *importButton = home->findChild<QPushButton *>("homeImport");
    QVERIFY(importButton && importButton->isVisible() && !importButton->icon().isNull());
    QVERIFY(!window.findChild<QAction *>("undoEdit")->isEnabled());
    QVERIFY(!window.findChild<QAction *>("pasteTopic")->isEnabled());
    const QString captures = qEnvironmentVariable("LINGYA_UI_DETAIL_CAPTURE_DIR");
    if (!captures.isEmpty())
    {
        QVERIFY(QDir().mkpath(captures));
        QTest::qWait(30);
        QVERIFY(window.grab().save(QDir(captures).filePath("01-首页-1536.png")));
    }
    window.resize(800, 650);
    QTest::qWait(30);
    QCOMPARE(window.width(), 800);
    if (!captures.isEmpty())
        QVERIFY(window.grab().save(QDir(captures).filePath("02-首页-800.png")));
    window.findChild<QPushButton *>("homeContinue")->click();
    QVERIFY(!home->isVisible());
    QCOMPARE(ProjectJson::toJson(doc->project()), snapshot);
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(view->transform(), transform);
    QVERIFY(doc->isModified());
    QVERIFY(commands->canUndo());
    QVERIFY(window.findChild<QAction *>("undoEdit")->isEnabled());
    window.resize(1536, 960);
    window.findChild<QAction *>("fitTopic")->trigger();
    QTest::qWait(30);
    if (!captures.isEmpty())
        QVERIFY(window.grab().save(QDir(captures).filePath("03-内联样式-1536.png")));
    doc->setClean();
}

void TstUi::homeTemplates_data()
{
    QTest::addColumn<QString>("kind");
    for (const QString kind : {"mindmap", "fishbone", "flowchart", "gantt"})
        QTest::newRow(qPrintable(kind)) << kind;
}

void TstUi::homeTemplates()
{
    QFETCH(QString, kind);
    MainWindow window;
    window.showHomePage();
    window.findChild<QPushButton *>(QStringLiteral("homeTemplate_") + kind)->click();
    auto *doc = window.findChild<ProjectDocument *>();
    QCOMPARE(std::visit([](const auto &s) { return s.kind; }, doc->project().sheets.first()), kind);
    QCOMPARE(ProjectValidator::validate(doc->project()).size(), 0);
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
    QVERIFY(!doc->isModified());
    if (kind == "fishbone")
        QCOMPARE(std::get<TreeSheet>(doc->project().sheets.first()).nodes.size(), 7);
    QTemporaryDir files;
    const QString path = files.filePath(kind + ".lingya");
    QVERIFY(window.saveProjectTo(path));
    const auto loaded = FileService::load(path);
    QVERIFY(std::holds_alternative<Project>(loaded));
    QCOMPARE(ProjectJson::toJson(std::get<Project>(loaded)), ProjectJson::toJson(doc->project()));
}

void TstUi::homeRecentsAndCancelProtectContent()
{
    QTemporaryDir files;
    const QString path = files.filePath(QStringLiteral("首页最近工程.lingya"));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, canvasProject(1, 1))));
    SettingsService::addRecentFile(path);
    MainWindow window;
    window.show();
    QVERIFY(window.renameRootTo(QStringLiteral("未保存内容")));
    auto *doc = window.findChild<ProjectDocument *>();
    const auto initial = ProjectJson::toJson(doc->project());
    const auto revision = doc->sessionRevision();
    window.showHomePage();
    auto *list = window.findChild<QListWidget *>("homeRecentFiles");
    QVERIFY(list->count() > 0);
    list->setCurrentRow(0);
    QTimer::singleShot(0, &window,
                       [&window]
                       {
                           for (auto *box : window.findChildren<QMessageBox *>())
                               if (box->isVisible())
                                   box->button(QMessageBox::Cancel)->click();
                       });
    QTest::keyClick(list, Qt::Key_Return);
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(window.findChild<HomePage *>()->isVisible());
    QVERIFY(SettingsService::recentFiles().contains(path));
    const auto recentCommand = [list, &window](const char *command)
    {
        list->setCurrentRow(0);
        QTimer::singleShot(0, &window,
                           [command]
                           {
                               auto *menu =
                                   qobject_cast<QMenu *>(QApplication::activePopupWidget());
                               QVERIFY(menu);
                               const auto close = qScopeGuard([menu] { menu->close(); });
                               auto *action = menu->findChild<QAction *>(command);
                               QVERIFY(action);
                               action->trigger();
                           });
        emit list->customContextMenuRequested(list->visualItemRect(list->currentItem()).center());
    };
    recentCommand("pinRecentFile");
    QVERIFY(SettingsService::pinnedRecentFiles().contains(path));
    QVERIFY(list->item(0)->text().startsWith(QStringLiteral("置顶")));
    recentCommand("removeRecentFile");
    QVERIFY(!SettingsService::recentFiles().contains(path));
    QVERIFY(!SettingsService::pinnedRecentFiles().contains(path));
    QVERIFY(QFile::exists(path));
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    doc->setClean();
}

void TstUi::homeRecoveryReturnsToEditor()
{
    QTemporaryDir root;
    MainWindow::setRecoveryRootForTest(root.path());
    const auto restoreRoot =
        qScopeGuard([this] { MainWindow::setRecoveryRootForTest(m_recoveryDir.path()); });
    MainWindow window;
    const auto initial = ProjectJson::toJson(window.findChild<ProjectDocument *>()->project());
    const Project recovered =
        makeRecoveredProject(QStringLiteral("恢复工程"), QStringLiteral("从首页采用"));
    QVERIFY(std::holds_alternative<RecoveryService::SnapshotWrite>(
        RecoveryService::writeSnapshot(root.path(), recovered)));
    const auto snapshots = RecoveryService::list(root.path(), recovered.id);
    QVERIFY(!snapshots.isEmpty());
    window.showHomePage();
    QVERIFY(window.adoptRecoverySnapshot(snapshots.first()));
    QVERIFY(!window.findChild<HomePage *>()->isVisible());
    QCOMPARE(window.currentRootTitle(), QStringLiteral("从首页采用"));
    window.findChild<CommandService *>()->undo();
    QCOMPARE(ProjectJson::toJson(window.findChild<ProjectDocument *>()->project()), initial);
    window.findChild<ProjectDocument *>()->setClean();
}

void TstUi::presentationPlaybackRestoresEditor()
{
    auto project = canvasProject(2, 1);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    tree.nodes[tree.rootId].collapsed = true;
    auto route = PresentationController::defaultRoute(tree);
    for (const auto &node : tree.nodes)
        if (node.parentId && *node.parentId != tree.rootId)
            route.steps[1].nodeId = node.id;
    route.steps[1].speakerNote =
        QStringLiteral("这是中文演讲备注，长内容应当滚动且保留讲解画布。\n").repeated(160);
    project.routes.append(route);
    MainWindow window;
    window.show();
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    view->scale(1.1, 1.1);
    const auto transform = view->transform();
    const int horizontal = view->horizontalScrollBar()->value();
    const int vertical = view->verticalScrollBar()->value();
    const auto initial = ProjectJson::toJson(doc->project());
    const auto revision = doc->sessionRevision();
    QSignalSpy changed(doc, &ProjectDocument::changed);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("presentationRoutes");
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { dialog->reject(); });
        dialog->findChild<QComboBox *>("presentationRouteChoice")->setCurrentIndex(1);
        QTimer::singleShot(0, &window, [&] {
            auto *player = window.findChild<QDialog *>("presentationPlayer");
            QVERIFY(player);
            const auto exit = qScopeGuard([player] { player->reject(); });
            QVERIFY(player->isFullScreen());
            QTest::qWait(5);
            auto *directory = player->findChild<QComboBox *>("presentationStepDirectory");
            QVERIFY(directory && directory->count() == 3);
            QTest::keyClick(player, Qt::Key_End);
            QCOMPARE(directory->currentIndex(), 2);
            QVERIFY(!player->findChild<QPushButton *>("presentationNext")->isEnabled());
            directory->showPopup();
            auto *choices = directory->view();
            QTRY_VERIFY(choices->isVisible());
            QTest::mouseClick(choices->viewport(), Qt::LeftButton, Qt::NoModifier,
                              choices->visualRect(directory->model()->index(1, 0)).center());
            QCOMPARE(directory->currentIndex(), 1);
            QCOMPARE(player->findChild<QLabel *>("presentationVisibleNote")->text(),
                     route.steps[1].speakerNote);
            const QString preview = qEnvironmentVariable("LINGYA_H065_CAPTURE_DIR");
            auto *presenterView = player->findChild<QGraphicsView *>("presentationCanvas");
            QVERIFY(presenterView);
            const auto highlightInView = [presenterView] {
                const auto visible = presenterView->mapToScene(presenterView->viewport()->rect())
                                         .boundingRect();
                for (auto *item : presenterView->scene()->items())
                    if (item->zValue() == 2 && item->type() == QGraphicsPathItem::Type)
                        return visible.contains(item->sceneBoundingRect());
                return false;
            };
            QTRY_VERIFY(highlightInView());
            if (!preview.isEmpty()) {
                // 等镜头完成 300 毫秒的过渡，保留当前步骤的稳定画面。
                QTest::qWait(350);
                QVERIFY(QDir().mkpath(preview));
                QVERIFY(player->grab().save(preview + "/04-讲解步骤.png"));
            }
            directory->showPopup();
            QTest::keyClick(choices, Qt::Key_Escape);
            QTRY_VERIFY(!choices->isVisible());
            QVERIFY(player->isVisible());
            QTest::keyClick(player, Qt::Key_Home);
            QCOMPARE(directory->currentIndex(), 0);
            QTest::keyClick(player, Qt::Key_Right);
            QVERIFY(player->findChild<QLabel *>("presentationHeading")
                        ->text()
                        .contains(QStringLiteral("2 / 3")));
            QTest::keyClick(player, Qt::Key_Left);
            QVERIFY(!player->findChild<QLabel *>("presentationVisibleNote")->isVisible());
            player->findChild<QPushButton *>("presentationNext")->click();
            player->findChild<QCheckBox *>("presentationShowNote")->setChecked(true);
            QCOMPARE(player->findChild<QLabel *>("presentationVisibleNote")->text(), route.steps[1].speakerNote);
            auto *notes = player->findChild<QScrollArea *>("presentationNoteScroll");
            QVERIFY(notes);
            QTRY_VERIFY(notes->verticalScrollBar()->maximum() > 0);
            QVERIFY(notes->height() <= 160);
            auto *canvas = player->findChild<QGraphicsView *>("presentationCanvas");
            QVERIFY(canvas->height() > 250);
            QCOMPARE(canvas->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
            QCOMPARE(canvas->verticalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
            QVERIFY(player->findChild<QPushButton *>("presentationNext")->isVisible());
            QTest::keyClick(player, Qt::Key_Space);
            QCOMPARE(player->findChild<QPushButton *>("presentationPause")->text(), QStringLiteral("继续计时"));
            const QString capture = qEnvironmentVariable("LINGYA_COMPLETION_CAPTURE_DIR");
            if (!capture.isEmpty()) {
                QDir().mkpath(capture);
                QVERIFY(player->grab().save(capture + "/04-分支讲解.png"));
            }
        });
        dialog->findChild<QPushButton *>("playPresentation")->click();
    });
    window.findChild<QAction *>("managePresentation")->trigger();
    QCOMPARE(changed.count(), 0);
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(view->transform(), transform);
    QCOMPARE(view->horizontalScrollBar()->value(), horizontal);
    QCOMPARE(view->verticalScrollBar()->value(), vertical);
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
    QVERIFY(!doc->isModified());
}

void TstUi::exportDialogIsReadOnly()
{
    MainWindow window;
    window.show();
    loadEditorFixture(window, canvasProject(2, 1));
    auto *doc = window.findChild<ProjectDocument *>();
    const auto initial = ProjectJson::toJson(doc->project());
    QSignalSpy changed(doc, &ProjectDocument::changed);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("exportDialog");
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { dialog->reject(); });
        auto *format = dialog->findChild<QComboBox *>("exportFormat");
        format->setCurrentIndex(1);
        QVERIFY(dialog->findChild<QLabel *>("exportInfo")->text().contains(QStringLiteral("页")));
        const QString capture = qEnvironmentVariable("LINGYA_COMPLETION_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            QDir().mkpath(capture);
            QVERIFY(dialog->grab().save(capture + "/05-分页导出.png"));
        }
        format->setCurrentIndex(2);
        QVERIFY(!dialog->findChild<QDoubleSpinBox *>("exportScale")->isEnabled());
    });
    window.findChild<QAction *>("exportSheet")->trigger();
    QCOMPARE(changed.count(), 0);
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
}

void TstUi::aiMapApplyOnceAndUndo()
{
    registerAiMetaTypes();
    FakeAiProvider provider;
    SessionSecretStore store;
    store.setApiKey("test-only", false);
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    window.show();
    auto *doc = window.findChild<ProjectDocument *>();
    const auto initial = ProjectJson::toJson(doc->project());
    const int count = doc->project().sheets.size();
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("aiWorkspace");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard([dialog] { dialog->reject(); });
                           auto *panel = dialog->findChild<AiPanel *>("hostAiPanel");
                           QVERIFY(panel);
                           dialog->findChild<QPushButton *>("aiGenerateMap")->click();
                           auto *apply = dialog->findChild<QPushButton *>("aiApply");
                           QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 3000);
                           const QString capture = qEnvironmentVariable("LINGYA_AI_CAPTURE_DIR");
                           if (!capture.isEmpty())
                           {
                               QDir().mkpath(capture);
                               QVERIFY(dialog->grab().save(capture + "/06-AI导图预览_假响应.png"));
                           }
                           apply->click();
                           QCOMPARE(doc->project().sheets.size(), count + 1);
                           QVERIFY(!apply->isEnabled());
                           apply->click();
                           QCOMPARE(doc->project().sheets.size(), count + 1);
                       });
    window.findChild<QAction *>("showAiWorkspace")->trigger();
    window.findChild<CommandService *>()->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
    doc->setClean();
}

void TstUi::aiStaleProposalKeepsCurrentContent()
{
    registerAiMetaTypes();
    FakeAiProvider provider;
    SessionSecretStore store;
    store.setApiKey("test-only", false);
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    auto *doc = window.findChild<ProjectDocument *>();
    const auto sheet = std::get<TreeSheet>(doc->project().sheets.first());
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("aiWorkspace");
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto *panel = dialog->findChild<AiPanel *>("hostAiPanel");
            dialog->findChild<QPushButton *>("aiGenerateMap")->click();
            auto *apply = dialog->findChild<QPushButton *>("aiApply");
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 3000);
            auto *previewTree = panel->findChild<QTreeWidget *>("aiMapTree");
            QCOMPARE(previewTree->topLevelItem(0)->child(0)->text(0), QStringLiteral("需求分析"));
            QVERIFY(window.renameRootTo(QStringLiteral("生成后修改")));
            const auto current = ProjectJson::toJson(doc->project());
            QSignalSpy changed(doc, &ProjectDocument::changed);
            apply->click();
            QCOMPARE(changed.count(), 0);
            QCOMPARE(ProjectJson::toJson(doc->project()), current);
            QVERIFY(
                panel->findChild<QLabel *>("aiStatus")->text().contains(QStringLiteral("修改")));
        });
    window.findChild<QAction *>("showAiWorkspace")->trigger();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("生成后修改"));
    doc->setClean();
}

void TstUi::aiRejectedDraftKeepsPriorPreviewRevision()
{
    FakeAiProvider provider;
    SessionSecretStore store;
    store.setApiKey("test-only", false);
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    window.show();
    loadEditorFixture(window, canvasProject(1, Limits::kAiDraftMaxNodes));
    auto *doc = window.findChild<ProjectDocument *>();
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("aiWorkspace");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard([dialog] { dialog->reject(); });
                           dialog->findChild<QPushButton *>("aiGenerateMap")->click();
                           auto *apply = dialog->findChild<QPushButton *>("aiApply");
                           QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 3000);
                           QVERIFY(window.renameRootTo(QStringLiteral("生成后修改")));

                           dialog->findChild<QTabWidget *>("aiWorkflowTabs")->setCurrentIndex(1);
                           dialog->findChild<QComboBox *>("aiSourceScope")->setCurrentIndex(1);
                           dialog->findChild<QPushButton *>("aiGenerateDraft")->click();
                           auto *status = dialog->findChild<QLabel *>("aiStatus");
                           QVERIFY(status->text().contains(QStringLiteral("来源最多100个主题")));
                           QVERIFY(apply->isEnabled());
                           const auto current = ProjectJson::toJson(doc->project());
                           apply->click();
                           QVERIFY(status->text().contains(QStringLiteral("修改")));
                           QCOMPARE(ProjectJson::toJson(doc->project()), current);
                       });
    window.findChild<QAction *>("showAiWorkspace")->trigger();
    doc->setClean();
}

void TstUi::aiDraftEditApplyAndManage()
{
    registerAiMetaTypes();
    const auto project = canvasProject(2, 1);
    const auto tree = std::get<TreeSheet>(project.sheets.first());
    UiDraftProvider provider(tree.rootId);
    SessionSecretStore store;
    store.setApiKey("test-only", false);
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    window.show();
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("aiWorkspace");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard([dialog] { dialog->reject(); });
                           auto *panel = dialog->findChild<AiPanel *>("hostAiPanel");
                           dialog->findChild<QPushButton *>("aiGenerateDraft")->click();
                           auto *apply = dialog->findChild<QPushButton *>("aiApply");
                           QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 3000);
                           QVERIFY(provider.lastBody["messages"]
                                       .toArray()[1]
                                       .toObject()["content"]
                                       .toString()
                                       .contains(tree.rootId));
                           panel->findChild<QPlainTextEdit *>("aiSectionText")
                               ->setPlainText(QStringLiteral("采用前已编辑的中文正文"));
                           const QString capture = qEnvironmentVariable("LINGYA_AI_CAPTURE_DIR");
                           if (!capture.isEmpty())
                           {
                               QDir().mkpath(capture);
                               QVERIFY(dialog->grab().save(capture + "/07-AI文稿编辑_假响应.png"));
                           }
                           apply->click();
                           QCOMPARE(doc->project().drafts.size(), 1);
                           QCOMPARE(doc->project().drafts.first().sections.first().text,
                                    QStringLiteral("采用前已编辑的中文正文"));
                           QVERIFY(doc->project().drafts.first().sourceHash);
                           QVERIFY(!apply->isEnabled());
                       });
    window.findChild<QAction *>("showAiWorkspace")->trigger();
    const auto adopted = ProjectJson::toJson(doc->project());
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("draftManager");
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            QVERIFY(dialog->findChild<QLabel *>("draftSourceStatus")
                        ->text()
                        .contains(QStringLiteral("一致")));
            dialog->findChild<QPlainTextEdit *>("draftText")
                ->setPlainText(QStringLiteral("稿件管理中的新正文"));
            dialog->findChild<QPushButton *>("saveDraftText")->click();
            dialog->findChild<QPushButton *>("copyDraftText")->click();
            QVERIFY(
                QApplication::clipboard()->text().contains(QStringLiteral("稿件管理中的新正文")));
            QTest::qWait(10);
            const QString capture = qEnvironmentVariable("LINGYA_AI_CAPTURE_DIR");
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(capture + "/08-工程文字稿.png"));
        });
    window.findChild<QAction *>("manageDrafts")->trigger();
    window.findChild<CommandService *>()->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), adopted);
    doc->setClean();
}

void TstUi::exportCanvasWritesWithoutSelectionState()
{
    const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard(
        [native] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native); });
    QTemporaryDir dir;
    MainWindow window;
    window.show();
    loadEditorFixture(window, canvasProject(2, 1));
    auto *doc = window.findChild<ProjectDocument *>();
    const auto initial = ProjectJson::toJson(doc->project());
    const auto revision = doc->sessionRevision();
    QSignalSpy changed(doc, &ProjectDocument::changed);
    const auto exportImage = [&](const QString &path)
    {
        QTimer::singleShot(
            0, &window,
            [&window, path]
            {
                auto *dialog = window.findChild<QDialog *>("exportDialog");
                QVERIFY(dialog);
                const auto close = qScopeGuard([dialog] { dialog->reject(); });
                QTimer::singleShot(
                    0, &window,
                    [&window, path]
                    {
                        auto *picker = window.findChild<QFileDialog *>();
                        QVERIFY(picker);
                        picker->selectFile(path);
                        QVERIFY(QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection));
                    });
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            });
        window.findChild<QAction *>("exportSheet")->trigger();
    };
    const QString first = dir.filePath(QStringLiteral("原选中.png")),
                  second = dir.filePath(QStringLiteral("剪切标记.png"));
    exportImage(first);
    QVERIFY(QFile::exists(first));
    const auto nodes = canvasNodes(window.findChild<QGraphicsView *>("topicPreview"));
    for (auto *node : nodes)
    {
        node->setSelected(false);
        node->setCutPending(true);
    }
    exportImage(second);
    QVERIFY(QFile::exists(second));
    const QImage left(first), right(second);
    QVERIFY(!left.isNull());
    QCOMPARE(left, right);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(doc->project()), initial);
}

void TstUi::preferencesKeepDocumentAndDefaultShortcuts()
{
    const auto original = AppearanceService::read();
    const auto originalStyle = qApp->styleSheet();
    const auto restore = qScopeGuard(
        [&]
        {
            AppearanceService::write(original);
            qApp->setStyleSheet(originalStyle);
        });
    MainWindow window;
    window.show();
    auto *doc = window.findChild<ProjectDocument *>();
    const auto json = ProjectJson::toJson(doc->project());
    const auto revision = doc->sessionRevision();
    auto *create = window.findChild<QAction *>("newProject");
    const auto previous = create->shortcut();
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("preferencesDialog");
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            auto *edit = dialog->findChild<QKeySequenceEdit *>("shortcut_newProject");
            auto *other = dialog->findChild<QKeySequenceEdit *>("shortcut_openProject");
            QVERIFY(edit);
            QVERIFY(other);
            dialog->findChild<QTabWidget *>("preferenceTabs")->setCurrentIndex(1);
            const auto dir = qEnvironmentVariable("LINGYA_FINAL_CAPTURE_DIR");
            if (!dir.isEmpty())
            {
                QDir().mkpath(dir);
                QVERIFY(dialog->grab().save(dir + "/09-设置与快捷键.png"));
            }
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            edit->setKeySequence(other->keySequence());
            buttons->button(QDialogButtonBox::Save)->click();
            QVERIFY(!dialog->findChild<QLabel *>("preferenceError")->text().isEmpty());
            QCOMPARE(create->shortcut(), previous);
            edit->setKeySequence(QKeySequence("Ctrl+Alt+J"));
            auto *theme = dialog->findChild<QComboBox *>("preferenceTheme");
            theme->setCurrentIndex(theme->findData("lavender"));
            buttons->button(QDialogButtonBox::Save)->click();
        });
    window.findChild<QAction *>("showPreferences")->trigger();
    QCOMPARE(create->shortcut(), QKeySequence("Ctrl+Alt+J"));
    QVERIFY(qApp->styleSheet().contains("#675087"));
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("preferencesDialog");
            QVERIFY(dialog);
            const auto close = qScopeGuard([&] { dialog->reject(); });
            auto *choice = dialog->findChild<QComboBox *>("preferenceTheme");
            QVERIFY(choice->findData("system") >= 0 && choice->findData("dark") >= 0);
            choice->setCurrentIndex(choice->findData("dark"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
    window.findChild<QAction *>("showPreferences")->trigger();
    QVERIFY(qApp->styleSheet().contains("#18221F"));
    const auto ribbon = window.findChild<QTabWidget *>("ribbonTabs")->grab().toImage();
    const int x = ribbon.width() - 8;
    // 标签右侧的空白应与功能区同色，防止系统样式重画悬空的双线。
    for (int y = 0; y < 2; ++y)
        QCOMPARE(ribbon.pixelColor(x, y), ribbon.pixelColor(x, 5));
    const auto captures = qEnvironmentVariable("LINGYA_H060_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(window.grab().save(QDir(captures).filePath("深色外观.png")));
    QCOMPARE(ProjectJson::toJson(doc->project()), json);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
}

void TstUi::searchLocatesAcrossSheetsWithoutContentHistory()
{
    auto project = canvasProject(1, 0);
    auto extra = ProjectFactory::createMindmap(QStringLiteral("第二张"));
    auto sheet = std::get<TreeSheet>(extra.sheets.first());
    sheet.name = QStringLiteral("第二张");
    sheet.nodes[sheet.rootId].title = QStringLiteral("跨表中文目标");
    project.sheets.append(sheet);
    MainWindow window;
    window.show();
    loadEditorFixture(window, project);
    auto *doc = window.findChild<ProjectDocument *>();
    const auto revision = doc->sessionRevision();
    const auto sheets = ProjectJson::toJson(doc->project()).value("sheets");
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("projectSearch");
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { dialog->reject(); });
            dialog->findChild<QLineEdit *>("searchQuery")->setText(QStringLiteral("中文目标"));
            auto *list = dialog->findChild<QListWidget *>("searchResults");
            QCOMPARE(list->count(), 1);
            const auto dir = qEnvironmentVariable("LINGYA_FINAL_CAPTURE_DIR");
            if (!dir.isEmpty())
            {
                QDir().mkpath(dir);
                QVERIFY(dialog->grab().save(dir + "/10-跨表搜索定位.png"));
            }
            dialog->findChild<QPushButton *>("locateSearchResult")->click();
        });
    window.findChild<QAction *>("showSearch")->trigger();
    QCOMPARE(doc->project().activeSheetId, sheet.id);
    QCOMPARE(window.currentRootTitle(), QStringLiteral("跨表中文目标"));
    QCOMPARE(doc->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(doc->project()).value("sheets"), sheets);
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
    doc->setClean();
}

void TstUi::visualControlsStayInsideBounds_data()
{
    QTest::addColumn<int>("width");
    QTest::newRow("compact") << 800;
    QTest::newRow("laptop") << 1366;
    QTest::newRow("wide") << 1536;
}

void TstUi::visualControlsStayInsideBounds()
{
    QFETCH(int, width);
    MainWindow window;
    loadEditorFixture(window, canvasProject(3, 2));
    window.resize(width, 900);
    window.show();
    QTest::qWait(40);
    const QString captures = qEnvironmentVariable("LINGYA_VISUAL_QA_DIR");
    const auto save = [&](QWidget *widget, const QString &name)
    {
        if (captures.isEmpty())
            return;
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(widget->grab().save(
            QDir(captures).filePath(QString::number(width) + "-" + name + ".png")));
    };
    QCOMPARE(window.findChild<QToolButton *>("chrome_undoEdit")->text(), QStringLiteral("撤销"));
    QCOMPARE(window.findChild<QToolButton *>("chrome_redoEdit")->text(), QStringLiteral("重做"));
    const auto undo =
        window.findChild<QAction *>("undoEdit")->icon().pixmap(QSize(24, 24), 1.0).toImage();
    const auto redo =
        window.findChild<QAction *>("redoEdit")->icon().pixmap(QSize(24, 24), 1.0).toImage();
    QCOMPARE(undo.mirrored(true, false), redo);
    // 链接图标四边保持透明留白，不允许笔画越界被裁。
    const auto link =
        window.findChild<QAction *>("openNodeLink")->icon().pixmap(QSize(24, 24), 1.0).toImage();
    for (int i = 0; i < 24; ++i)
    {
        QCOMPARE(qAlpha(link.pixel(i, 0)), 0);
        QCOMPARE(qAlpha(link.pixel(i, 23)), 0);
        QCOMPARE(qAlpha(link.pixel(0, i)), 0);
        QCOMPARE(qAlpha(link.pixel(23, i)), 0);
    }
    auto *tabs = window.findChild<QTabWidget *>("ribbonTabs");
    for (int index : {0, 1, 2, 5})
    {
        tabs->setCurrentIndex(index);
        QTest::qWait(20);
        auto *scroll = qobject_cast<QScrollArea *>(tabs->widget(index));
        QVERIFY(scroll);
        if (width == 800)
        {
            for (auto *tool : scroll->findChildren<QToolButton *>())
            {
                if (tool->isVisible())
                {
                    const QRect bounds(tool->mapTo(scroll->viewport(), QPoint()), tool->size());
                    QVERIFY2(scroll->viewport()->rect().contains(bounds), qPrintable(tool->text()));
                }
            }
        }
        for (auto *label : scroll->findChildren<QLabel *>())
        {
            if (!label->isVisible())
                continue;
            const QPoint top = label->mapTo(scroll->viewport(), QPoint(0, 0));
            QVERIFY2(top.y() >= 0 && top.y() + label->height() <= scroll->viewport()->height(),
                     qPrintable(label->text()));
        }
        save(&window, QStringLiteral("工具栏-%1").arg(index));
    }
    const auto tagButtons = window.findChildren<QToolButton *>("chrome_editNodeTags");
    QCOMPARE(tagButtons.size(), 2);
    QVERIFY(tagButtons[0]->text() != tagButtons[1]->text());
    window.findChild<QAction *>("editNodeTags")->setEnabled(false);
    window.findChild<QAction *>("editNodeTags")->setEnabled(true);
    QVERIFY(tagButtons[0]->text() != tagButtons[1]->text());
    auto *slider = window.findChild<QSlider *>("canvasZoomSlider");
    if (slider->isVisible())
    {
        QVERIFY(slider->height() >= 28);
        const auto image = slider->grab().toImage();
        const auto green = [](QColor color)
        { return color.green() > color.red() + 25 && color.alpha() > 200; };
        for (int x = 0; x < image.width(); ++x)
        {
            QVERIFY(!green(image.pixelColor(x, 0)));
            QVERIFY(!green(image.pixelColor(x, image.height() - 1)));
        }
        save(slider, "缩放");
    }
    if (width == 1536)
    {
        for (auto *dock : window.findChildren<QDockWidget *>())
        {
            if (!dock->isVisible())
                continue;
            save(dock, dock->objectName());
            auto *floatButton = dock->findChild<QToolButton *>("dockFloat");
            auto *closeButton = dock->findChild<QToolButton *>("dockClose");
            QVERIFY(floatButton && closeButton);
            QVERIFY(floatButton->isVisible() && closeButton->isVisible());
            QVERIFY(dock->titleBarWidget()->rect().contains(floatButton->geometry()));
            QVERIFY(dock->titleBarWidget()->rect().contains(closeButton->geometry()));
            floatButton->click();
            QVERIFY(dock->isFloating());
            QTest::qWait(20);
            save(dock, dock->objectName() + "-浮动");
            floatButton->click();
            QVERIFY(!dock->isFloating());
            closeButton->click();
            QVERIFY(!dock->isVisible());
            dock->toggleViewAction()->trigger();
            QVERIFY(dock->isVisible());
        }
        QToolTip::showText(window.mapToGlobal(QPoint(180, 180)), QStringLiteral("检查当前工程"),
                           &window);
        QTest::qWait(30);
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->inherits("QTipLabel") && widget->isVisible())
                save(widget, "悬停提示");
        QToolTip::hideText();
        QTimer::singleShot(
            30, &window,
            [&]
            {
                auto *dialog = window.findChild<QDialog *>("aiWorkspace");
                QVERIFY(dialog);
                const auto close = qScopeGuard([&] { dialog->reject(); });
                auto *spin = dialog->findChild<QSpinBox *>("aiMaxNodes");
                QVERIFY(spin);
                QStyleOptionSpinBox option;
                option.initFrom(spin);
                option.frame = true;
                option.buttonSymbols = QAbstractSpinBox::UpDownArrows;
                option.stepEnabled =
                    QAbstractSpinBox::StepUpEnabled | QAbstractSpinBox::StepDownEnabled;
                const auto up = spin->style()->subControlRect(QStyle::CC_SpinBox, &option,
                                                              QStyle::SC_SpinBoxUp, spin);
                const auto down = spin->style()->subControlRect(QStyle::CC_SpinBox, &option,
                                                                QStyle::SC_SpinBoxDown, spin);
                QVERIFY(spin->rect().contains(up));
                QVERIFY(spin->rect().contains(down));
                QVERIFY(up.width() >= 24 && down.width() >= 24);
                QVERIFY(!up.intersects(down));
                spin->setValue(20);
                QTest::mouseClick(spin, Qt::LeftButton, Qt::NoModifier, up.center());
                QCOMPARE(spin->value(), 21);
                QTest::mouseClick(spin, Qt::LeftButton, Qt::NoModifier, down.center());
                QCOMPARE(spin->value(), 20);
                save(dialog, "AI创作-未请求网络");
            });
        window.findChild<QAction *>("showAiWorkspace")->trigger();
    }
    window.findChild<ProjectDocument *>()->setClean();
}

#include "interaction_cases.inc"
#include "interop_cases.inc"
#include "sprout_companion_cases.inc"
#include "home_library_cases.inc"
#include "command_search_cases.inc"

QTEST_MAIN(TstUi)
#include "tst_ui.moc"
