#include <QtTest>

#include <QUuid>

#include "commands/CommandService.h"
#include "commands/ReviewCommands.h"
#include "document/ProjectDocument.h"
#include "domain/Domain.h"
#include "domain/ProjectFactory.h"
#include "domain/ProjectValidator.h"
#include "features/ReviewService.h"
#include "features/ReviewSession.h"
#include "services/ProjectJson.h"

using namespace lingya;

namespace {

TreeSheet& treeOf(Project& project) {
    return std::get<TreeSheet>(project.sheets.first());
}

const TreeSheet& treeOf(const Project& project) {
    return std::get<TreeSheet>(project.sheets.first());
}

ID addRawNode(Project& project, const ID& parentId, int order, const QString& title,
              const QString& note = QString()) {
    TreeNode node;
    node.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    node.parentId = parentId;
    node.order = order;
    node.title = title;
    node.note = note;
    node.contentRevision = 1;
    treeOf(project).nodes.insert(node.id, node);
    return node.id;
}

}  // namespace

// 复习卡片命令（X01；L-017 自评写回）。所有写入经CommandService::applyEdit，
// 因此这里同时验证“失败不改数据/单步撤销/无操作不入历史”三条既有语义。
class TstReviewCommands : public QObject {
    Q_OBJECT

private slots:
    // 自评写回
    void gradeMasteredWritesStatusAndTimestamp();
    void gradeReviewedWritesReviewStatus();
    void gradeAgainResetsIntervalAndSkipsHistory();
    void gradeUnknownCardReturnsNotFound();
    void gradePreservesEditHistory();
    void spacedSchedulePersistsAndRestores();
    // 卡片增删
    void addCardExtractsFrontAndBack();
    void addCardRejectsDuplicateNode();
    void addCardRejectsNodeWithoutContent();
    void addCardsUsesOneUndoStep();
    void addCardsRejectsInvalidBatch();
    void removeCardAndUndoRestores();
    // 源变化处置
    void refreshFromSourceKeepsIdStatusAndReviewedAt();
    void keepCustomAndMakeStandaloneChangeMode();
    // 存盘往返
    void gradedCardSurvivesSaveAndReload();
};

void TstReviewCommands::gradeMasteredWritesStatusAndTimestamp() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const auto added = review.addCard(document.project().activeSheetId, rootId);
    QVERIFY(std::holds_alternative<ID>(added));
    const ID cardId = std::get<ID>(added);
    QVERIFY(!document.project().cards.first().lastReviewedAt.has_value());

    const auto graded = review.gradeCard(cardId, ReviewMark::Mastered);
    QVERIFY(std::holds_alternative<bool>(graded));
    const ReviewCard& card = document.project().cards.first();
    QCOMPARE(card.status, QStringLiteral("mastered"));
    QCOMPARE(card.reviewIntervalDays.value_or(0), 3);
    QVERIFY(card.lastReviewedAt.has_value());
    QVERIFY(card.lastReviewedAt->isValid());
    // 时间按UTC记录（避免跨时区出现“未来时间”或时区漂移）
    QCOMPARE(card.lastReviewedAt->timeSpec(), Qt::UTC);
    QVERIFY(card.lastReviewedAt->secsTo(QDateTime::currentDateTimeUtc()) <= 5);
}

void TstReviewCommands::spacedSchedulePersistsAndRestores()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("间隔复习"));
    const ID root = treeOf(project).rootId;
    addRawNode(project, root, 0, QStringLiteral("答案"));
    ProjectDocument document;
    document.replaceProject(project);
    CommandService history(&document);
    ReviewCommands review(&history, &document);
    const auto created = review.addCard(document.project().activeSheetId, root);
    QVERIFY(std::holds_alternative<ID>(created));
    const ID id = std::get<ID>(created);
    for (int days : {1, 3, 7, 15, 30})
    {
        QVERIFY(std::holds_alternative<bool>(review.gradeCard(id, ReviewMark::Reviewed)));
        const auto &card = document.project().cards.first();
        QCOMPARE(card.reviewIntervalDays, std::optional<int>(days));
        const QDate lastDate = card.lastReviewedAt->toLocalTime().date();
        QVERIFY(!ReviewService::isDue(card, lastDate.addDays(days - 1)));
        QVERIFY(ReviewService::isDue(card, lastDate.addDays(days)));
    }
    const auto saved = ProjectJson::toJson(document.project());
    const auto loaded = ProjectJson::fromObject(saved);
    QVERIFY(std::holds_alternative<Project>(loaded));
    const auto &scheduled = std::get<Project>(loaded).cards.first();
    QCOMPARE(scheduled.reviewIntervalDays, std::optional<int>(30));
    QCOMPARE(ReviewService::nextIntervalDays(scheduled, ReviewMark::Mastered), 30);
    history.undo();
    QVERIFY(document.project().cards.isEmpty());
    history.redo();
    QVERIFY(std::holds_alternative<bool>(review.refreshFromSource(id)));
    QCOMPARE(document.project().cards.first().reviewIntervalDays, scheduled.reviewIntervalDays);
    auto old = scheduled;
    old.status = QStringLiteral("mastered");
    old.reviewIntervalDays.reset();
    const auto date = old.lastReviewedAt->toLocalTime().date();
    QVERIFY(!ReviewService::isDue(old, date.addDays(6)));
    QVERIFY(ReviewService::isDue(old, date.addDays(7)));
    QCOMPARE(ReviewService::nextIntervalDays(old, ReviewMark::Mastered), 30);
}

void TstReviewCommands::gradeReviewedWritesReviewStatus() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Reviewed)));
    QCOMPARE(document.project().cards.first().status, QStringLiteral("review"));
}

void TstReviewCommands::gradeAgainResetsIntervalAndSkipsHistory()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    service.clearHistory();

    // 重试写入一天间隔，回到本轮队尾，编辑撤销栈仍然为空。
    const qint64 revisionBefore = document.sessionRevision();
    const auto again = review.gradeCard(cardId, ReviewMark::Again);
    QVERIFY(std::holds_alternative<bool>(again));
    QCOMPARE(document.project().cards.first().status, QStringLiteral("review"));
    QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), 1);
    QVERIFY(document.project().cards.first().lastReviewedAt.has_value());
    QCOMPARE(document.sessionRevision(), revisionBefore + 1);
    QVERIFY(!service.canUndo());
}

void TstReviewCommands::gradeUnknownCardReturnsNotFound() {
    ProjectDocument document;
    document.replaceProject(ProjectFactory::createMindmap(QStringLiteral("复习")));
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const auto graded = review.gradeCard(QStringLiteral("no-such-card"), ReviewMark::Mastered);
    QVERIFY(std::holds_alternative<AppError>(graded));
    QCOMPARE(std::get<AppError>(graded).code, QStringLiteral("NOT_FOUND"));
    QVERIFY(document.project().cards.isEmpty());
    QVERIFY(!service.canUndo());
}

void TstReviewCommands::gradePreservesEditHistory()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    document.setClean();
    QVERIFY(std::holds_alternative<bool>(service.applyEdit(
        QStringLiteral("改工程名"), [](Project &p) { p.title = QStringLiteral("新名字"); })));
    for (int day : {1, 3, 7, 15})
    {
        QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Reviewed)));
        QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), day);
    }
    QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Again)));
    QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), 1);
    service.undo();
    QCOMPARE(document.project().title, project.title);
    QVERIFY(document.isModified()); // 复习进度仍需保存。
    QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), 1);
    QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Reviewed)));
    QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), 3);
    QVERIFY(service.canRedo());
    service.redo();
    QCOMPARE(document.project().cards.first().reviewIntervalDays.value_or(0), 3);
}

void TstReviewCommands::addCardExtractsFrontAndBack() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));
    addRawNode(project, rootId, 1, QStringLiteral("子主题二"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const auto added = review.addCard(document.project().activeSheetId, rootId);
    QVERIFY(std::holds_alternative<ID>(added));

    const ReviewCard& card = document.project().cards.first();
    QCOMPARE(card.id, std::get<ID>(added));
    QCOMPARE(card.sheetId, document.project().activeSheetId);
    QCOMPARE(card.nodeId, rootId);
    QCOMPARE(card.front, QStringLiteral("中心主题"));
    // 备注为空时背面取直属子节点按order拼接
    QCOMPARE(card.back, QStringLiteral("子主题一\n子主题二"));
    QCOMPARE(card.status, QStringLiteral("new"));
    QCOMPARE(card.mode, QStringLiteral("linked"));
    QCOMPARE(card.sourceState, QStringLiteral("ok"));
    QVERIFY(!card.sourceHash.isEmpty());
    QCOMPARE(ReviewService::detectSourceState(card, document.project()), QStringLiteral("ok"));
}

void TstReviewCommands::addCardRejectsDuplicateNode() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);
    const ID sheetId = document.project().activeSheetId;

    QVERIFY(std::holds_alternative<ID>(review.addCard(sheetId, rootId)));
    const auto again = review.addCard(sheetId, rootId);
    QVERIFY(std::holds_alternative<AppError>(again));
    QCOMPARE(std::get<AppError>(again).code, QStringLiteral("CARD_EXISTS"));
    QCOMPARE(document.project().cards.size(), 1);
}

void TstReviewCommands::addCardRejectsNodeWithoutContent() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID leafId = addRawNode(project, treeOf(project).rootId, 0, QStringLiteral("叶子"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    // 叶子节点：无备注、无子节点 → 背面为空，不生成空卡
    const auto added = review.addCard(document.project().activeSheetId, leafId);
    QVERIFY(std::holds_alternative<AppError>(added));
    QCOMPARE(std::get<AppError>(added).code, QStringLiteral("NO_CONTENT"));
    QVERIFY(document.project().cards.isEmpty());
}

void TstReviewCommands::addCardsUsesOneUndoStep()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID root = treeOf(project).rootId;
    const ID first =
        addRawNode(project, root, 0, QStringLiteral("主题一"), QStringLiteral("答案一"));
    const ID second =
        addRawNode(project, root, 1, QStringLiteral("主题二"), QStringLiteral("答案二"));
    const ID sheet = project.activeSheetId;
    ProjectDocument document;
    document.replaceProject(project);
    CommandService history(&document);
    const auto revision = document.sessionRevision();

    const auto result =
        ReviewCommands(&history, &document).addCards({{sheet, second}, {sheet, first}});
    QVERIFY(std::holds_alternative<QVector<ID>>(result));
    const auto &ids = std::get<QVector<ID>>(result);
    QCOMPARE(ids.size(), 2);
    QCOMPARE(document.sessionRevision(), revision + 1);
    QCOMPARE(document.project().cards.size(), 2);
    QCOMPARE(document.project().cards.at(0).nodeId, second);
    QCOMPARE(document.project().cards.at(1).nodeId, first);
    QCOMPARE(document.project().cards.at(0).id, ids.at(0));
    QCOMPARE(document.project().cards.at(1).id, ids.at(1));

    history.undo();
    QVERIFY(document.project().cards.isEmpty());
    QVERIFY(!history.canUndo());
    history.redo();
    QCOMPARE(document.project().cards.size(), 2);
    QCOMPARE(document.project().cards.at(0).id, ids.at(0));
    QCOMPARE(document.project().cards.at(1).id, ids.at(1));
}

void TstReviewCommands::addCardsRejectsInvalidBatch()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID root = treeOf(project).rootId;
    const ID ready = addRawNode(project, root, 0, QStringLiteral("有答案"), QStringLiteral("备注"));
    const ID empty = addRawNode(project, root, 1, QStringLiteral("无答案"));
    const ID sheet = project.activeSheetId;
    ProjectDocument document;
    document.replaceProject(project);
    CommandService history(&document);
    ReviewCommands review(&history, &document);
    const auto existing = review.addCard(sheet, root);
    QVERIFY(std::holds_alternative<ID>(existing));
    history.clearHistory();
    const auto revision = document.sessionRevision();

    const QVector<QPair<ID, QString>> invalid{
        {root, QStringLiteral("CARD_EXISTS")},
        {ready, QStringLiteral("CARD_EXISTS")},
        {empty, QStringLiteral("NO_CONTENT")},
        {QStringLiteral("missing"), QStringLiteral("NO_CONTENT")},
    };
    for (const auto &[node, code] : invalid)
    {
        const auto result = review.addCards({{sheet, ready}, {sheet, node}});
        QVERIFY(std::holds_alternative<AppError>(result));
        QCOMPARE(std::get<AppError>(result).code, code);
    }
    const auto noSelection = review.addCards({});
    QVERIFY(std::holds_alternative<QVector<ID>>(noSelection));
    QVERIFY(std::get<QVector<ID>>(noSelection).isEmpty());
    QCOMPARE(document.sessionRevision(), revision);
    QCOMPARE(document.project().cards.size(), 1);
    QCOMPARE(document.project().cards.first().id, std::get<ID>(existing));
    QVERIFY(!history.canUndo());
}

void TstReviewCommands::removeCardAndUndoRestores() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    service.clearHistory();

    QVERIFY(std::holds_alternative<bool>(review.removeCard(cardId)));
    QVERIFY(document.project().cards.isEmpty());
    service.undo();
    QCOMPARE(document.project().cards.size(), 1);
    QCOMPARE(document.project().cards.first().id, cardId);

    const auto missing = review.removeCard(QStringLiteral("no-such-card"));
    QVERIFY(std::holds_alternative<AppError>(missing));
    QCOMPARE(std::get<AppError>(missing).code, QStringLiteral("NOT_FOUND"));
}

void TstReviewCommands::refreshFromSourceKeepsIdStatusAndReviewedAt() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Mastered)));
    const QDateTime reviewedAt = *document.project().cards.first().lastReviewedAt;

    // 改源节点标题后，卡片应判定为changed
    Project changed = document.project();
    TreeNode& root = treeOf(changed).nodes[rootId];
    root.title = QStringLiteral("中心主题（改）");
    document.replaceProject(changed);
    QCOMPARE(ReviewService::detectSourceState(document.project().cards.first(), document.project()),
             QStringLiteral("changed"));

    QVERIFY(std::holds_alternative<bool>(review.refreshFromSource(cardId)));
    const ReviewCard& card = document.project().cards.first();
    QCOMPARE(card.id, cardId);                                   // ID保留
    QCOMPARE(card.front, QStringLiteral("中心主题（改）"));        // 正反面跟随源
    QCOMPARE(card.status, QStringLiteral("mastered"));            // 学习状态保留
    QVERIFY(card.lastReviewedAt.has_value());                     // BUG-017：最近复习时间不能丢
    QCOMPARE(*card.lastReviewedAt, reviewedAt);
    QCOMPARE(card.sourceState, QStringLiteral("ok"));
    QCOMPARE(ReviewService::detectSourceState(card, document.project()), QStringLiteral("ok"));
}

void TstReviewCommands::keepCustomAndMakeStandaloneChangeMode() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));

    QVERIFY(std::holds_alternative<bool>(review.keepCustom(cardId)));
    QCOMPARE(document.project().cards.first().mode, QStringLiteral("custom"));
    QCOMPARE(document.project().cards.first().sourceState, QStringLiteral("ok"));

    service.undo();
    QCOMPARE(document.project().cards.first().mode, QStringLiteral("linked"));

    QVERIFY(std::holds_alternative<bool>(review.makeStandalone(cardId)));
    QCOMPARE(document.project().cards.first().mode, QStringLiteral("custom"));
    QCOMPARE(document.project().cards.first().sourceState, QStringLiteral("missing"));

    // 未知卡片：三条处置命令统一返回NOT_FOUND
    const auto unknown = review.makeStandalone(QStringLiteral("no-such-card"));
    QVERIFY(std::holds_alternative<AppError>(unknown));
    QCOMPARE(std::get<AppError>(unknown).code, QStringLiteral("NOT_FOUND"));
}

void TstReviewCommands::gradedCardSurvivesSaveAndReload() {
    Project project = ProjectFactory::createMindmap(QStringLiteral("复习往返"));
    const ID rootId = treeOf(project).rootId;
    addRawNode(project, rootId, 0, QStringLiteral("子主题一"));

    ProjectDocument document;
    document.replaceProject(project);
    CommandService service(&document);
    ReviewCommands review(&service, &document);

    const ID cardId = std::get<ID>(review.addCard(document.project().activeSheetId, rootId));
    QVERIFY(std::holds_alternative<bool>(review.gradeCard(cardId, ReviewMark::Mastered)));
    const QDateTime reviewedAt = *document.project().cards.first().lastReviewedAt;

    const QByteArray bytes = ProjectJson::toBytes(document.project());
    const auto reloaded = ProjectJson::fromBytes(bytes);
    QVERIFY(std::holds_alternative<Project>(reloaded));
    const Project& loaded = std::get<Project>(reloaded);
    QVERIFY(ProjectValidator::validate(loaded).isEmpty());

    QCOMPARE(loaded.cards.size(), 1);
    const ReviewCard& card = loaded.cards.first();
    QCOMPARE(card.status, QStringLiteral("mastered"));
    QVERIFY(card.lastReviewedAt.has_value());
    QCOMPARE(card.lastReviewedAt->toUTC(), reviewedAt);
}

QTEST_APPLESS_MAIN(TstReviewCommands)
#include "tst_reviewcommands.moc"
