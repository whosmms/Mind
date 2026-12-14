#pragma once
#include "app/PropertyControls.h"
#include "domain/Domain.h"
#include "services/ExportService.h"
#include "services/FileService.h"
#include "services/RecoveryService.h"
#include "services/SyncService.h"
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QTransform>
#include <optional>

// Qt类前向声明必须位于全局作用域，不能进入lingya命名空间
class QAction;
class QNetworkAccessManager;
class QMenu;
class QGraphicsScene;
class QGraphicsView;
class QStackedWidget;
class QCloseEvent;
class QEvent;
class QObject;
class QTimer;
class QTreeWidget;
class QComboBox;
class QTableView;
class QPushButton;
class QTabWidget;
class QPlainTextEdit;
class QRubberBand;
class QResizeEvent;
class QScreen;
class QVBoxLayout;

namespace lingya {

// 项目内类型前向声明
class CanvasMotion;
class CommandService;
class NodeItem;
class ProjectDocument;
class RecoveryDialog;
class LoginDialog;
class OnlineAuthService;
class SyncService;
class UserFilesDialog;
class TaskTableModel;
class IssuePanel;
class HomePage;
class SproutCompanion;
class AiService;

// 主窗口（原设计§3 src/app/MainWindow：装配页面、服务与控制器）
// M0范围：中文界面 + 纵向闭环“根节点→改名→保存→关闭→重开”（原设计§12 M0），
// 覆盖R01根主题编辑与R04文件管理的最小路径；完整编辑器为M1+。
// 交互细则按原设计§5.2：Ctrl+Z/Y撤销重做、Ctrl+S保存、Ctrl+Shift+S另存、F2重命名。
// M1补充：恢复快照（规范§11.3、原设计§8）——30秒定时写脏文档快照、启动预览对话框、
// 采用走CommandService事务；快照与正式保存状态分离，清理只针对应用自建快照。
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // 可注入认证服务用于隔离协议测试；注入后生命周期归窗口管理。
    explicit MainWindow(QWidget* parent = nullptr, OnlineAuthService* authService = nullptr,
                        QNetworkAccessManager* syncTransport = nullptr);
    ~MainWindow() override;
    // 首页仅切换会话视图；选择模板/文件时才复用未保存保护与加载流程。
    void showHomePage();
    // 自动测试可注入隔离服务；生产按凭据存储与既有工厂装配，不自动联网。
    void setAiServiceForTest(AiService *service);
    // 任务徽标图元的数据键，供宿主与消费者测试定位；不是持久化字段。
    static constexpr int kTaskBadgeRole = 0x21C2;

    // 打开指定路径的工程（命令行参数/文件关联入口）；成功返回true，失败弹中文提示并保持原工程
    bool openFile(const QString& path);

    // 甘特图接入点（M3/R13，丙调用）：把甘特视图装入中央区第2页并切换过去；
    // 重复调用替换旧视图；传nullptr为无操作
    void setGanttView(QGraphicsView* view);

    // 恢复快照启动预览（规范§11.3）：列出全部工程快照供用户预览决定采用；
    // 无快照时无任何界面。已打开预览对话框时重复调用为无操作
    void offerRecoverySnapshots();

    // 采用一份快照：经CommandService事务写入唯一文档（统一规范§7.1/§12），可撤销；
    // 采用成功后保留磁盘快照直至正式保存或明确放弃，并清空文件路径与外部戳
    // （快照≠正式保存，原设计§8：不记录来源路径，首次保存走“另存为”）：
    // 采用后的内容尚未落盘，此刻崩溃仍须可再次恢复。失败返回false并保持原状
    bool adoptRecoverySnapshot(const RecoveryService::SnapshotInfo& info);

    // 测试注入恢复根目录（规范§19.1隔离，同QSettings重定向模式）；传空恢复默认QStandardPaths路径
    static void setRecoveryRootForTest(const QString& path);

    // ---- 登录会话（2026-10-25新增需求，D-M2-02；未登录时全部行为维持现状）----
    // 登录：经SessionService校验；成功建立会话并刷新菜单/状态栏，失败返回false
    bool loginSession(const QString& userName, const QString& password);
    // 退出登录：仅清除会话，不影响当前工程与文件路径
    void logoutSession();
    bool isLoggedIn() const;
    QString sessionUserName() const;

    // 登录态保存：仅命名，落当前用户专有文件夹（不能指定位置，D-M2-02）。
    // 对话框入口与测试共用；成功后走与正式保存相同的状态流（清快照/记录最近文件）
    bool saveProjectToOwned(const QString& name);

    // 打开“我的文件”中的指定文件（对话框入口与测试共用）
    bool openOwnedFile(const QString& name);

    // 测试注入会话根目录（默认AppLocalDataLocation；账号库与users/均在其下）
    static void setSessionRootForTest(const QString& path);

    // 将当前活动工作表根节点改名为title（对话框入口与测试共用）；失败返回false并保持原值
    bool renameRootTo(const QString& title);
    // 兼容旧版本地文件操作。导出副本不改变云端保存目标。
    bool exportProjectTo(const QString &path);
    bool saveProjectTo(const QString& path);
    // 当前活动工作表根节点标题（测试与后续大纲视图共用）
    QString currentRootTitle() const;
    // 当前工程ID（恢复快照按工程ID组织，测试与后续多工程特性共用）
    QString currentProjectId() const;

protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    // 30秒定时回调（Limits::kRecoverySnapshotIntervalMs）：仅脏文档且内容变化时写快照（§11.2）
    void writeRecoverySnapshot();

private:
    void buildCompletionActions();
    void showAiWorkspace();
    void showSearch();
    void showPreferences();
    void applyUserShortcuts();
    void manageDrafts();
    void openDraftManager(const ID &draftId);
    void createDraftFromBranch(const ID &rootId);
    void managePresentation();
    void playPresentation(const PresentationRoute &route, QScreen *audienceScreen);
    void exportCurrentSheet();
    ExportService::Snapshot captureCanvas() const;
    void buildMenus();
    void buildEditorChrome();
    void updateEditorChrome();
    void resizeEditorChrome();
    void buildHomePage();
    void setSproutVisible(bool visible);
    void returnFromHome();
    void refreshHomePage();
    void createFromHome(const QString &kind);
    void buildInlineStyle(QVBoxLayout *layout);
    void buildInlineIcons(QVBoxLayout *layout);
    void buildInlineNotes(QVBoxLayout *layout);
    const BaseNode *selectedCanvasNode() const;
    const Task *selectedPropertyTask() const;
    bool hasCurrentInlineProperties() const;
    void updateInlineProperties();
    void applyInlineStyle(bool reset = false);
    void applyInlineIcon(const QString &id);
    void applyInlineNotes();
    void rememberInlineNotes();
    void queueInlineNotes();
    bool commitInlineNotes(const QPair<ID, ID> &target);
    bool commitAllInlineNotes();
    void rebuildRecentMenu();       // 重建“最近文件”子菜单（R04，数据来自SettingsService）
    void openRecentFile(const QString& path);
    void newProject();
    void openProject();
    void openLocalProject();
    QVector<QString> visibleRecentFiles() const;
    void importMindMap();
    bool importMindMapFile(const QString &path);
    bool saveProject(bool saveAs);
    void renameSelectedNode();
    enum class TitleEditKind
    {
        Rename,
        Child,
        Sibling,
        FlowSuccessor
    };
    void beginCanvasTitle(TitleEditKind kind, const ID &nodeId,
                          const std::optional<QPointF> &position = std::nullopt);
    bool finishCanvasTitle(bool accept, bool focusCanvas = false, ID *createdId = nullptr);
    bool handleCanvasTitleEvent(QObject *watched, QEvent *event);
    void placeCanvasTitleEditor();
    bool navigateCanvas(int key);
    bool handleCanvasGesture(QObject *watched, QEvent *event);
    void editSelectedNodeProperties();
    void editSelectedNodeTags();
    void editSelectedNodeStyle();
    void editNodeStyle(bool global);
    void buildEditorActions(QMenu *editMenu);
    void buildFlowActions(QMenu *editMenu);
    const FlowSheet *activeFlowSheet() const;
    void rebuildFlowCanvas(const FlowSheet &sheet);
    void drawFlowEdges(const FlowSheet &sheet);
    void cancelFlowGesture();
    void editFlowNode(bool create);
    void editFlowEdge(const ID &edgeId = ID{}, const ID &sourceId = ID{},
                      const QString &sourcePort = QString(), const ID &targetId = ID{},
                      const QString &targetPort = QString());
    void deleteFlowSelection();
    void layoutFlow();
    bool handleFlowEvent(QObject *watched, QEvent *event);
    bool handleTreeCanvasEvent(QObject *watched, QEvent *event);
    bool handleCanvasContextMenu(QObject *watched, QEvent *event);
    void cancelTreeDrag();
    QPointF alignTreeDrag(const QPointF &delta, bool preview);
    void drawTreeLinks(const TreeSheet &display);
    void focusBranch();
    static QSet<ID> branchIds(const TreeSheet &sheet, const ID &rootId);
    void addBranchLearningActions(QMenu &menu, const ID &rootId);
    void exitBranchFocus();
    QRectF focusedBranchBounds() const;
    void applyBranchFocus(const TreeSheet &sheet);
    void resetTreeLayout();
    void quickAddNode(const ID &nodeId);
    void showTemplates(bool insertSheet);
    void showVersionHistory();
    void recordSavedVersion(const QString &path);
    bool syncSaveTargetAllowed(const QString &path);
    void finishFormalSave(const QString &path, const QString &syncError);
    void configureCloudSync();
    void enableCloudSync();
    void showCloudProjects();
    void showPendingProjects();
    void beginCloudProject();
    bool saveCloudProject(bool copy = false);
    void resetCloudProject();
    void renameProject();
    QString cloudStatus();
    void chooseNodeImage(const ID &nodeId);
    void insertCanvasImage(const QPointF &position);
    QVector<CanvasImage> activeImages() const;
    void drawCanvasImages();
    bool handleImageEvent(QObject *watched, QEvent *event);
    void applyImportedImage(const std::variant<QString, AppError> &imported, const ID &nodeId,
                            const QPointF &position);
    void buildOfflineActions(QMenu *viewMenu);
    void refreshOfflineViews();
    void addTaskBadges();
    void selectTask(ID taskId, bool locateSource = false);
    void editTask(ID taskId);
    struct ReviewScope
    {
        ID sheetId;
        QSet<ID> topics;
        QString label;
    };
    void manageReviewCards(ID cardId = {}, std::optional<ReviewScope> scope = std::nullopt);
    std::variant<QVector<ID>, AppError> addReviewTopics(QWidget *parent,
                                                        const std::optional<ReviewScope> &scope);
    void locateIssue(ID sheetId, ID targetId);
    void rebuildSheets();
    void createSheet();
    void renameSheet();
    void deleteSheet();
    void copySelection(bool cut);
    void pasteSelection();
    void pasteOutlineAsChildren();
    void moveSelection(const ID &nodeId, const ID &parentId, const ID &beforeId = ID{});
    void editRelations();
    void editAnnotations();
    void editComments();
    void addDecorations(const TreeSheet &sheet);
    void selectNewNode(const ID &id);
    void openSelectedNodeLink();
    void addChildToSelection();
    void addSiblingToSelection();
    void deleteSelection();
    void rebuildOutline();
    void rebuildTagFilter();
    void applyOutlineTagFilter();
    void showGanttView(bool forTaskLocation = false);
    QVector<Task> visibleGanttTasks(bool includeLocationOverride = true) const;
    const GanttSheet *ganttTaskFilter(bool includeLocationOverride = true) const;
    bool isTaskVisibleInGantt(const ID &taskId, bool includeLocationOverride = true) const;
    bool hasVisibleGanttTasks() const;
    void setCanvasZoom(qreal zoom, const std::optional<QPoint> &anchor = std::nullopt);
    void fitCanvas();
    void toggleBranch(const ID &id);
    QAction *m_foldAction = nullptr;
    void selectNode(const ID &nodeId);
    void syncCanvasSelection();
    void focusSelectedNode();
    bool confirmDiscard();          // 换工程/关闭时提供保存、放弃、取消（原设计§8）
    void loadNewDocument(Project project, bool needsSave = false);
    void rebuildCanvas();
    void addFishboneEdges(const TreeSheet &display);
    void onDocumentChanged();
    void updateStatusLine();        // 状态栏统一拼装：文档状态+恢复快照备注
    void showLoginDialog();
    void showOnlineAccount(bool serviceSettings = false);
    QString activeSessionRoot() const;
    void showOwnedFilesDialog();
    void updateSessionActions();    // 登录/退出登录/我的文件菜单项的可用性
    const TreeSheet* activeTreeSheet() const;

    ProjectDocument* m_doc = nullptr;
    CommandService* m_commands = nullptr;
    QGraphicsScene* m_scene = nullptr;
    QGraphicsView* m_view = nullptr;
    QTreeWidget *m_outline = nullptr;
    QComboBox *m_tagFilter = nullptr;
    QComboBox *m_sheetSelector = nullptr;
    ID m_outlineSheetId;
    ID m_displaySheetId;
    QSet<ID> m_unfilteredCollapsed;
    bool m_filterWasActive = false;
    ID m_dragNodeId;
    QMap<ID, QPointF> m_treeDragOrigins;
    QPointF m_treePressScene;
    bool m_treeStructuralDrag = false;
    bool m_keepCanvasView = false;
    QSet<ID> m_multiSelection;
    ID m_pendingRelation;
    ID m_selectedImageId, m_dragImageId;
    QPointF m_imageDragOrigin, m_imagePress;
    QSizeF m_imageSizeOrigin;
    bool m_imageResize = false, m_imageMoved = false;
    ID m_flowDragNodeId, m_flowPortNodeId, m_selectedFlowEdge;
    QString m_flowPort;
    QPointF m_flowDragOrigin;
    ID m_flowPendingNodeId, m_flowDragEdgeId;
    QString m_flowPendingPort, m_flowDragHandle;
    QPointF m_flowPointer;
    bool m_flowDragMoved = false;
    qint64 m_flowGestureRevision = -1;
    QTableView *m_taskTable = nullptr;
    TaskTableModel *m_taskModel = nullptr;
    IssuePanel *m_issuePanel = nullptr;
    ID m_selectedTaskId;
    bool m_ganttTaskLocation = false; // 问题定位临时全量显示，不写回工作表筛选。
    bool m_refreshingViews = false;
    bool m_checksDirty = true;
    bool m_chromeUpdating = false;
    bool m_compactChrome = false;
    bool m_restorePropertyDock = false;
    bool m_restoreOutlineAfterGantt = false;
    bool m_narrowOutline = false;
    bool m_restoreOutlineAfterNarrow = false;
    HomePage *m_homePage = nullptr;
    SproutCompanion *m_sprout = nullptr;
    QPointer<AiService> m_aiService;
    bool m_homeVisible = false;
    int m_pageBeforeHome = 0;
    QByteArray m_editorWindowState;
    QList<QPair<QPointer<QAction>, bool>> m_homeActionStates;
    PropertyControls m_properties;
    ID m_propertySheetId, m_propertyNodeId;
    qint64 m_propertyRevision = -1;
    bool m_updatingInline = false;
    BaseNode m_propertyInitial;
    NodeStyleOverride m_propertyStyle;
    std::optional<NodeStyleOverride> m_copiedNodeStyle;
    struct InlineNotesDraft
    {
        std::optional<QString> note, link;
        QString error;
    };
    QMap<QPair<ID, ID>, InlineNotesDraft> m_inlineNotesDrafts;
    QMetaObject::Connection m_notesFocusConnection;
    struct CanvasTitleEdit
    {
        TitleEditKind kind;
        ID projectId, sheetId, nodeId;
        QString initial;
        std::optional<QPointF> position;
        ID previewId;
        std::optional<Sheet> preview;
    };
    std::optional<CanvasTitleEdit> m_canvasTitleEdit;
    QPointer<QPlainTextEdit> m_canvasTitleEditor;
    bool m_canvasTitlePreedit = false;
    bool m_spaceHeld = false, m_spacePanned = false, m_boxSelecting = false;
    Qt::MouseButton m_panButton = Qt::NoButton;
    QPoint m_gestureStart, m_scrollStart;
    QRubberBand *m_selectionBand = nullptr;
    QPoint m_dragStart;
    ID m_cutNodeId, m_cutSheetId, m_cutProjectId;
    qint64 m_cutRevision = -1;
    QByteArray m_cutToken;
    QString m_editorNote;
    QMap<ID, QStringList> m_annotationMembers;
    ID m_selectedNodeId;                       // 临时选择状态，不持久化、不进入撤销历史
    struct BranchFocus
    {
        ID sheetId, nodeId, originalSelection;
        QTransform transform;
        QPointF center;
        QRectF sceneRect;
        QPoint scrollBars;
    };
    std::optional<BranchFocus> m_branchFocus;
    static constexpr int kTreeEdgeParentRole = 0x21C8;
    NodeItem *canvasItem(const BaseNode &node, const QFont &font, const NodeStyle &style);
    void discardUnusedNodes(const QSet<ID> &used);
    QPointer<QPushButton> m_showAllTasks, m_restoreTaskFilter, m_editTaskButton, m_locateTask;
    QTabWidget *m_ribbonTabs = nullptr;
    CanvasMotion *m_motion = nullptr;
    ID m_canvasSheet, m_canvasProject;
    QMap<ID, NodeItem *> m_nodeItems;          // 非拥有指针；图元由m_scene销毁
    QString m_canvasError;
    QStackedWidget* m_centralStack = nullptr;  // 页0思维导图画布 / 页1甘特图（M3）
    QWidget* m_ganttPage = nullptr;            // 甘特页当前内容（占位或丙的视图）
    QString m_filePath;             // 磁盘路径只存在本机会话（原设计§8）
    bool m_historyCopy = false;     // 历史副本第一次保存需要新路径
    // 已加载文件的外部状态戳（§11.3外部修改检测）；新建未命名或另存新路径时为空
    std::optional<FileService::FileStamp> m_fileStamp;
    QMenu* m_recentMenu = nullptr;  // 文件菜单内“最近文件”子菜单（R04）
    QAction* m_undoAction = nullptr;
    QAction* m_redoAction = nullptr;
    QAction *m_siblingAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QAction *m_propertiesAction = nullptr;
    QAction *m_styleAction = nullptr;
    QAction *m_tagsAction = nullptr;
    QAction *m_openLinkAction = nullptr;
    QTimer* m_recoveryTimer = nullptr;     // 30秒恢复快照定时器（仅脏文档生效）
    QString m_recoveryRoot;                // 恢复快照根目录（测试可注入）
    std::optional<QDateTime> m_lastBackupAt;      // 无值为尚未备份，无效时间表示写盘失败
    RecoveryDialog* m_recoveryDialog = nullptr;   // 启动预览对话框（同一时刻至多一个）
    QString m_sessionRoot;                  // 会话根目录（账号库+users/；测试可注入）
    OnlineAuthService *m_onlineAuth = nullptr;
    SyncService *m_sync = nullptr;
    SyncService::CloudRef m_cloudRef;
    QString m_cloudOwner;
    QTimer *m_cloudTimer = nullptr;
    bool m_confirmingDiscard = false;
    bool m_startupBlank = false;
    QString m_syncSaveError;
    bool m_onlineSession = false;
    QAction *m_onlineAccountAction = nullptr;
    QString m_sessionUser;                  // 当前登录用户名；空=未登录（行为维持现状）
    QAction* m_loginAction = nullptr;
    QAction* m_logoutAction = nullptr;
    QAction* m_ownedFilesAction = nullptr;
    static QString s_recoveryRootForTest;  // 测试注入的恢复根目录覆盖
    static QString s_sessionRootForTest;   // 测试注入的会话根目录覆盖
};

}  // namespace lingya
