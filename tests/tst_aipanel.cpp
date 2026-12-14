#include <QtTest>

#include "ai/AiService.h"
#include "ai/FakeAiProvider.h"
#include "ai/SecretStore.h"
#include "ui/AiPanel.h"

#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTextBrowser>

using namespace lingya;

// AI 面板测试（X05/X06）：材料→生成→预览→应用；失败与取消提示。
class TstAiPanel : public QObject {
    Q_OBJECT

private slots:
    void idleDisablesApply();
    void mapGenerationShowsPreviewAndApplies();
    void draftContextFailureKeepsPriorProposal();
    void draftGenerationRequiresFreshContext();
    void failureShowsErrorCode();
    void cancelShowsCanceled();
    void testConnectionShowsModel();
    void providerRebuildCancelsBeforeDestroy();
    void providerRebuildShowsAbortedStatus();
    void setProviderSwapsAndNotifies();
};

void TstAiPanel::idleDisablesApply() {
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));

    auto* applyButton = panel.findChild<QPushButton*>(QStringLiteral("aiApply"));
    QVERIFY(applyButton != nullptr);
    QVERIFY(!applyButton->isEnabled());
}

void TstAiPanel::mapGenerationShowsPreviewAndApplies() {
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));
    QVERIFY(service.setKey(QStringLiteral("sk-test"), false));

    panel.setSourceText(QStringLiteral("材料内容"));
    QSignalSpy applySpy(&panel, &AiPanel::applyMapRequested);

    auto* mapButton = panel.findChild<QPushButton*>(QStringLiteral("aiGenerateMap"));
    auto* applyButton = panel.findChild<QPushButton*>(QStringLiteral("aiApply"));
    auto* preview = panel.findChild<QTextBrowser*>(QStringLiteral("aiPreview"));
    QVERIFY(mapButton != nullptr);
    QVERIFY(applyButton != nullptr);
    QVERIFY(preview != nullptr);

    mapButton->click();
    QTRY_VERIFY_WITH_TIMEOUT(applyButton->isEnabled(), 3000);
    QVERIFY(preview->toPlainText().contains(QStringLiteral("软件工程")));

    applyButton->click();
    QCOMPARE(applySpy.count(), 1);
}

void TstAiPanel::draftContextFailureKeepsPriorProposal()
{
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    QVERIFY(service.setKey(QStringLiteral("本地测试占位"), false));
    panel.setSourceText(QStringLiteral("受控测试材料"));
    auto *tabs = panel.findChild<QTabWidget *>("aiWorkflowTabs");
    auto *mapButton = panel.findChild<QPushButton *>("aiGenerateMap");
    auto *draftButton = panel.findChild<QPushButton *>("aiGenerateDraft");
    auto *apply = panel.findChild<QPushButton *>("aiApply");
    auto *status = panel.findChild<QLabel *>("aiStatus");
    QVERIFY(tabs && mapButton && draftButton && apply && status);
    const auto sourceError = QStringLiteral("模拟来源超出范围");
    int sourceRequests = 0;
    connect(&panel, &AiPanel::contextRequested, &panel,
            [&](bool draft)
            {
                if (draft)
                {
                    ++sourceRequests;
                    panel.setDraftContext({}, sourceError);
                }
            });
    mapButton->click();
    QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 3000);
    const auto previousId = panel.currentRequestId();
    QVERIFY(!previousId.isEmpty());

    panel.setDraftSupported(false);
    QVERIFY(!draftButton->isEnabled());
    draftButton->click();
    QCOMPARE(sourceRequests, 0);
    QCOMPARE(tabs->currentIndex(), 0);
    QVERIFY(apply->isEnabled());

    panel.setDraftSupported(true);
    tabs->setCurrentIndex(1);
    draftButton->click();
    QCOMPARE(sourceRequests, 1);
    QCOMPARE(status->text(), sourceError);
    QCOMPARE(tabs->currentIndex(), 1);
    QVERIFY(!service.status().busy);
    QVERIFY(apply->isEnabled());
    QCOMPARE(panel.currentRequestId(), previousId);
    QSignalSpy applySpy(&panel, &AiPanel::applyMapRequested);
    apply->click();
    QCOMPARE(applySpy.count(), 1);
}

void TstAiPanel::draftGenerationRequiresFreshContext()
{
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    auto *tabs = panel.findChild<QTabWidget *>("aiWorkflowTabs");
    auto *draftButton = panel.findChild<QPushButton *>("aiGenerateDraft");
    auto *status = panel.findChild<QLabel *>("aiStatus");
    QVERIFY(tabs && draftButton && status);
    tabs->setCurrentIndex(1);

    GenerateDraftRequest stale;
    stale.sheetId = "stale-sheet";
    panel.setDraftContext(stale, QStringLiteral("上一次来源错误"));
    draftButton->click();
    QCOMPARE(status->text(), QStringLiteral("未取得文字稿来源，请重新选择后再试"));
    QVERIFY(!service.status().busy);
}

void TstAiPanel::failureShowsErrorCode() {
    FakeAiProvider provider;
    provider.setFailureMode(FakeAiProvider::FailureMode::AuthFailed);
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));
    QVERIFY(service.setKey(QStringLiteral("bad"), false));

    auto* status = panel.findChild<QLabel*>(QStringLiteral("aiStatus"));
    QVERIFY(status != nullptr);

    panel.findChild<QPushButton*>(QStringLiteral("aiGenerateMap"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("AUTH_FAILED")), 3000);
}

void TstAiPanel::cancelShowsCanceled() {
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));
    QVERIFY(service.setKey(QStringLiteral("sk-test"), false));

    auto* status = panel.findChild<QLabel*>(QStringLiteral("aiStatus"));
    auto* cancelButton = panel.findChild<QPushButton*>(QStringLiteral("aiCancel"));
    QVERIFY(status != nullptr);
    QVERIFY(cancelButton != nullptr);

    auto *preview = panel.findChild<QTextBrowser *>("aiPreview");
    auto *apply = panel.findChild<QPushButton *>("aiApply");
    QVERIFY(preview && apply);
    panel.findChild<QPushButton *>("aiGenerateMap")->click();
    QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled() && !preview->toPlainText().isEmpty(), 3000);
    provider.setLatencyMs(3000); // 第二次请求等待取消。
    panel.findChild<QPushButton*>(QStringLiteral("aiGenerateMap"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(cancelButton->isEnabled(), 1000);
    cancelButton->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("已取消")), 3000);
    QVERIFY(!apply->isEnabled());
    QVERIFY(preview->toPlainText().isEmpty());
}

void TstAiPanel::testConnectionShowsModel() {
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));
    QVERIFY(service.setKey(QStringLiteral("sk-test"), false));

    auto* status = panel.findChild<QLabel*>(QStringLiteral("aiStatus"));
    auto* testButton = panel.findChild<QPushButton*>(QStringLiteral("aiTestConnection"));
    QVERIFY(status != nullptr);
    QVERIFY(testButton != nullptr);

    testButton->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("连接成功")), 3000);
}

namespace {

// 记录 start/cancel/析构顺序：只断言"不崩"不够，UB 有时不崩（如去掉在途请求）
class RecordingProvider : public IAiProvider {
public:
    explicit RecordingProvider(QStringList* log, QObject* parent = nullptr)
        : IAiProvider(parent), m_log(log) {}
    ~RecordingProvider() override {
        m_log->append(QStringLiteral("destroyed"));
    }

    void start(const QString&, const QJsonObject&) override {
        m_log->append(QStringLiteral("start"));
    }
    void cancel(const QString&) override {
        m_log->append(QStringLiteral("cancel"));
    }

private:
    QStringList* m_log;
};

}  // namespace

void TstAiPanel::providerRebuildCancelsBeforeDestroy() {
    QStringList log;
    SessionSecretStore store;
    QVERIFY(store.setApiKey(QStringLiteral("k1"), false));

    AiService service(nullptr, &store);
    service.setProviderFactory(
        [&log] { return std::unique_ptr<IAiProvider>(new RecordingProvider(&log)); });

    GenerateMapRequest request;
    request.requestId = QStringLiteral("req-1");
    request.text = QStringLiteral("材料");
    QVERIFY(service.generateMap(request));   // 在途：RecordingProvider 不会完成

    // 密钥相同：不重建（避免打断在途请求）
    QVERIFY(service.setKey(QStringLiteral("k1"), false));
    QCOMPARE(log.count(QStringLiteral("start")), 1);
    QCOMPARE(log.count(QStringLiteral("destroyed")), 0);

    QVERIFY(service.setKey(QStringLiteral("k2"), false));
    const int cancelIndex = log.indexOf(QStringLiteral("cancel"));
    const int destroyedIndex = log.indexOf(QStringLiteral("destroyed"));
    QVERIFY2(cancelIndex >= 0, "旧 provider 的 cancel 未被调用");
    QVERIFY2(destroyedIndex >= 0, "旧 provider 未被析构");
    QVERIFY2(cancelIndex < destroyedIndex, "cancel 在析构之后调用（在已释放对象上）");
}

void TstAiPanel::providerRebuildShowsAbortedStatus() {
    QStringList log;
    SessionSecretStore store;
    QVERIFY(store.setApiKey(QStringLiteral("k1"), false));

    AiService service(nullptr, &store);
    AiPanel panel(&service);
    panel.setSourceText(QStringLiteral("受控测试材料"));
    service.setProviderFactory(
        [&log] { return std::unique_ptr<IAiProvider>(new RecordingProvider(&log)); });

    auto* status = panel.findChild<QLabel*>(QStringLiteral("aiStatus"));
    auto* mapButton = panel.findChild<QPushButton*>(QStringLiteral("aiGenerateMap"));
    QVERIFY(status != nullptr);
    QVERIFY(mapButton != nullptr);

    mapButton->click();   // RecordingProvider 不完成，面板停在"请求中…"
    QVERIFY(status->text().contains(QStringLiteral("请求中")));

    // 换密钥触发重建：在途请求要显式告知用户，不能被随后的"就绪"盖掉
    QVERIFY(service.setKey(QStringLiteral("k2"), false));
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("中止")), 3000);
}

void TstAiPanel::setProviderSwapsAndNotifies() {
    QStringList log;
    SessionSecretStore store;
    QVERIFY(store.setApiKey(QStringLiteral("k1"), false));

    // provider 声明在 service 之前：析构顺序为 service → second → first。将来若 ~AiService
    // 增加「先摘供应方」的逻辑，也不会在已释放对象上调用（与 d98d03e 修的 UAF 同类）。
    RecordingProvider first(&log);
    RecordingProvider second(&log);
    AiService service(nullptr, &store);
    service.setProvider(&first);

    GenerateMapRequest request;
    request.requestId = QStringLiteral("req-1");
    request.text = QStringLiteral("材料");
    QVERIFY(service.generateMap(request));   // 在途：first 不完成

    QSignalSpy failed(&service, &AiService::failed);
    service.setProvider(&second);

    QCOMPARE(log.count(QStringLiteral("cancel")), 1);   // 旧 provider 被取消
    QCOMPARE(failed.count(), 1);                        // 且用户收到了中止通知
    QCOMPARE(failed.first().at(0).value<AiError>().code, QStringLiteral("CANCELED"));
}

QTEST_MAIN(TstAiPanel)
#include "tst_aipanel.moc"
