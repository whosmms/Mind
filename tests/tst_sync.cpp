#include "AuthTestTransport.h"
#include "domain/ProjectFactory.h"
#include "services/FileService.h"
#include "services/SyncService.h"
#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

using namespace lingya;

namespace
{
const QString kOwnerA = "11111111-2222-3333-4444-555555555555";
const QString kOwnerB = "22222222-3333-4444-5555-666666666666";
const OnlineAuthService::Config kAuth{"https://abcdefghijklmnopqrst.supabase.co",
                                      "sb_publishable_offline_test_only_123456"};
const QByteArray kFirstTag = "\"12345678-1234-1234-1234-123456789123\"";
const QByteArray kSecondTag = "\"23456789-2345-2345-2345-234567891234\"";

SyncStore::Binding bindingFor(const QString &path, const ID &id)
{
    SyncStore::Binding value;
    value.scope = "test-owner";
    value.path = path;
    value.localId = id;
    value.remoteId = "12345678-1234-1234-1234-123456789123";
    return value;
}

auth_test::Reply cloudReply(int status, const QByteArray &tag, int revision, int delay = 0)
{
    auth_test::Reply reply{status, "{}", QNetworkReply::NoError, delay};
    reply.headers = {{"ETag", tag}, {"X-Lingya-Revision", QByteArray::number(revision)}};
    return reply;
}
} // namespace

class TstSync : public QObject
{
    Q_OBJECT
  private slots:
    void bundledLoginUsesNanjingWithoutUploading();
    void bundledDefaultsRespectSwitchPauseAndOverride();
    void recoveryOnlyQueuesBytesThatWereSaved();
    void previousVersionOnlyAdvancesAfterAcknowledgement();
    void transportReplaysAfterResponseLoss();
    void refreshOnceAndIgnoreOldSession();
    void previousAccountUploadRestartsOnlyForItsOwner();
    void saveAsUsesAnotherCloudId();
    void refreshTimeoutRetainsAccountAndResumesUpload();
    void pausedSavesResumeWithSameBindingAfterRestart();
    void failedSaveAsReleasesTargetAndKeepsSource();
    void sameStoreCanAcquireLockAfterOwnerExits();
    void cloudMutationsPersistWarningAndPauseOldUploads();
    void cloudMutationsRequireOwningQueue_data();
    void cloudMutationsRequireOwningQueue();
};

void TstSync::bundledLoginUsesNanjingWithoutUploading()
{
    QTemporaryDir directory, program;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService bundle(program.path(), nullptr, &authNetwork,
                             std::make_unique<SessionSecretStore>());
    QVERIFY(bundle.configure(kAuth));
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    auth.loadConfiguration(program.filePath("online-auth.json"));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QCOMPARE(sync.origin(), QUrl("https://175.27.233.210"));
    QVERIFY(!QFile::exists(directory.filePath("sync-settings.ini")));
    QVERIFY(!sync.binding(directory.filePath("local.lingya"), "local"));
    QVERIFY(!QFile::exists(directory.filePath("sync/sync.sqlite3")));
    QVERIFY(cloud.sent.isEmpty());
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync.session());
    QVERIFY(cloud.sent.isEmpty());
    cloud.replies << auth_test::Reply{200, "{}"};
    bool completed = false;
    sync.request(*sync.session(), "GET", "/v1/projects", {}, {},
                 [&](SyncService::Response result) { completed = result.ok(); });
    QTRY_VERIFY(completed);
    QCOMPARE(cloud.sent.size(), 1);
    QCOMPARE(cloud.sent.first().request.url(), QUrl("https://175.27.233.210/v1/projects"));
}

void TstSync::bundledDefaultsRespectSwitchPauseAndOverride()
{
    QTemporaryDir directory, program;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService bundle(program.path(), nullptr, &authNetwork,
                             std::make_unique<SessionSecretStore>());
    QVERIFY(bundle.configure(kAuth));
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    auth.loadConfiguration(program.filePath("online-auth.json"));
    {
        SyncService sync(directory.path(), &auth, nullptr, &cloud);
        QVERIFY(sync.configure(""));
        QVERIFY(sync.paused());
        auto other = kAuth;
        other.projectUrl = "https://zyxwvutsrqponmlkjihg.supabase.co";
        QVERIFY(auth.configure(other));
        QVERIFY(sync.origin().isEmpty());
        QVERIFY(auth.configure(kAuth));
        QCOMPARE(sync.origin(), SyncService::suggestedOrigin());
    }
    {
        SyncService sync(directory.path(), &auth, nullptr, &cloud);
        QVERIFY(sync.paused());
        QVERIFY(sync.configure("https://example.test"));
        QVERIFY(sync.configure(""));
    }
    SyncService restarted(directory.path(), &auth, nullptr, &cloud);
    QCOMPARE(restarted.origin(), QUrl("https://example.test"));
    QVERIFY(restarted.paused());
    QVERIFY(cloud.sent.isEmpty());
}

void TstSync::recoveryOnlyQueuesBytesThatWereSaved()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("local.lingya");
    auto project = ProjectFactory::createMindmap(QStringLiteral("保留本机内容"));
    auto binding = bindingFor(path, project.id);
    QByteArray recorded;
    QString operation;
    {
        SyncStore store(directory.path());
        QVERIFY(store.open());
        QVERIFY(store.bind(binding));
        const auto status = FileService::save(path, project,
                                              [&](const QString &, const QByteArray &bytes)
                                              {
                                                  recorded = bytes;
                                                  operation = store.prepare(binding, path, bytes);
                                              });
        QVERIFY(std::holds_alternative<qint64>(status));
        QVERIFY(!operation.isEmpty());
        QVERIFY(!store.claim(binding.scope));
        QVERIFY(!store.prepare(binding, path, "uncommitted bytes").isEmpty());
    }
    {
        SyncStore reopened(directory.path());
        QVERIFY(reopened.open());
        const auto job = reopened.claim(binding.scope);
        QVERIFY(job);
        QCOMPARE(job->operation, operation);
        QCOMPARE(job->content, recorded);
        QCOMPARE(std::get<FileService::FileStamp>(FileService::stamp(path)).sha256, job->digest);
        QVERIFY(reopened.acknowledge(*job, kFirstTag, 1));
        QVERIFY(!reopened.claim(binding.scope));
        QVERIFY(!reopened.binding(path, project.id, binding.scope)->pending);
    }
}

void TstSync::previousVersionOnlyAdvancesAfterAcknowledgement()
{
    QTemporaryDir directory;
    SyncStore store(directory.path());
    QVERIFY(store.open());
    auto bound = bindingFor(directory.filePath("local.lingya"), "local");
    QVERIFY(store.bind(bound));
    const auto first = store.prepare(bound, bound.path, "first");
    QVERIFY(store.finish(first, true));
    const auto inFlight = store.claim(bound.scope);
    QVERIFY(inFlight);
    QVERIFY(inFlight->base.isEmpty());

    const auto second = store.prepare(bound, bound.path, "second");
    QVERIFY(store.finish(second, true));
    QVERIFY(!store.claim("another-account"));
    const auto replay = store.claim(bound.scope);
    QVERIFY(replay);
    QCOMPARE(replay->operation, first);
    QCOMPARE(replay->content, QByteArray("first"));
    QVERIFY(replay->base.isEmpty());

    QVERIFY(store.acknowledge(*replay, kFirstTag, 1));
    const auto next = store.claim(bound.scope);
    QVERIFY(next);
    QCOMPARE(next->operation, second);
    QCOMPARE(next->base, kFirstTag);
    QVERIFY(store.pause(*next, true));
    QVERIFY(!store.claim(bound.scope));
    auto result = store.binding(bound.path, bound.localId, bound.scope);
    QVERIFY(result && result->conflict && result->pending);
}

void TstSync::transportReplaysAfterResponseLoss()
{
    QTemporaryDir directory;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(!sync.configure("http://example.test"));
    QVERIFY(!sync.configure("https://user@example.test"));
    QVERIFY(sync.configure("https://example.test:443/"));
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());

    const auto path = directory.filePath("project.lingya");
    auto project = ProjectFactory::createMindmap("First");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    const auto original = std::get<FileService::FileStamp>(FileService::stamp(path));
    cloud.replies << auth_test::Reply{0, {}, QNetworkReply::TimeoutError}
                  << cloudReply(201, kFirstTag, 1) << cloudReply(200, kSecondTag, 2);
    QVERIFY(sync.enable(path, project.id, original.sha256));
    QTRY_COMPARE(cloud.sent.size(), 1);
    project.title = "Second";
    SyncService::Save staged;
    const auto saved =
        FileService::save(path, project, original, [&](const QString &file, const QByteArray &bytes)
                          { staged = sync.prepareSave(file, path, project.id, bytes); });
    QVERIFY(std::holds_alternative<qint64>(saved));
    sync.finishSave(staged, true);
    QTRY_COMPARE(cloud.sent.size(), 3);
    const auto initial = cloud.sent.at(0);
    const auto replay = cloud.sent.at(1);
    const auto followup = cloud.sent.at(2);
    QCOMPARE(replay.request.url().host(), QStringLiteral("example.test"));
    QCOMPARE(replay.request.rawHeader("Idempotency-Key"),
             initial.request.rawHeader("Idempotency-Key"));
    QCOMPARE(replay.bytes, initial.bytes);
    QCOMPARE(replay.request.rawHeader("If-None-Match"), QByteArray("*"));
    QCOMPARE(replay.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
             int(QNetworkRequest::ManualRedirectPolicy));
    QCOMPARE(followup.request.rawHeader("If-Match"), kFirstTag);
    QVERIFY(followup.bytes != replay.bytes);
    const auto latest = std::get<FileService::FileStamp>(FileService::stamp(path));
    QTRY_COMPARE(sync.state(path, project.id, latest.sha256), SyncService::State::Synced);
}

void TstSync::refreshOnceAndIgnoreOldSession()
{
    QTemporaryDir directory;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(sync.configure("https://example.test"));
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync.session());
    const auto account = *sync.session();
    auto refreshed = auth_test::session();
    refreshed["access_token"] = "fake.changed.token";
    authNetwork.replies << auth_test::good(refreshed);
    cloud.replies << auth_test::Reply{401} << auth_test::Reply{200};
    int status = 0;
    sync.request(account, "GET", "/v1/projects", {}, {},
                 [&](const auto &reply) { status = reply.status; });
    QTRY_COMPARE(status, 200);
    QCOMPARE(cloud.sent.size(), 2);
    QCOMPARE(cloud.sent.last().request.rawHeader("Authorization"),
             QByteArray("Bearer fake.changed.token"));
    QCOMPARE(authNetwork.sent.last().request.url().query(),
             QStringLiteral("grant_type=refresh_token"));

    cloud.replies << auth_test::Reply{200, "{}", QNetworkReply::NoError, 180};
    bool ignored = false;
    sync.request(account, "GET", "/v1/projects", {}, {},
                 [&](const auto &reply) { ignored = !reply.ok(); });
    authNetwork.replies << auth_test::Reply{204, {}}
                        << auth_test::good(auth_test::session(kOwnerB, "second@example.com"));
    auth.logout();
    QTRY_VERIFY(!auth.busy());
    auth.login("second@example.com", "fake-password-123", false);
    QTRY_VERIFY(sync.session() && *sync.session() != account);
    QTRY_VERIFY(ignored);
    QCOMPARE(auth.syncAccess()->user, kOwnerB);
}

void TstSync::previousAccountUploadRestartsOnlyForItsOwner()
{
    QTemporaryDir directory;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(sync.configure("https://example.test"));
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());
    const auto path = directory.filePath("project.lingya");
    const auto project = ProjectFactory::createMindmap("Old account");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    const auto digest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
    cloud.replies << cloudReply(201, kFirstTag, 1, 180);
    QVERIFY(sync.enable(path, project.id, digest));
    QTRY_COMPARE(cloud.sent.size(), 1);
    authNetwork.replies << auth_test::Reply{204, {}}
                        << auth_test::good(auth_test::session(kOwnerB, "second@example.com"));
    auth.logout();
    QTRY_VERIFY(!auth.busy());
    auth.login("second@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());
    QVERIFY(!sync.binding(path, project.id));
    QTest::qWait(220);
    QCOMPARE(cloud.sent.size(), 1);

    cloud.replies << cloudReply(201, kFirstTag, 1);
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_COMPARE(cloud.sent.size(), 2);
    QCOMPARE(cloud.sent.last().request.rawHeader("Idempotency-Key"),
             cloud.sent.first().request.rawHeader("Idempotency-Key"));
    QTRY_COMPARE(sync.state(path, project.id, digest), SyncService::State::Synced);
}

void TstSync::saveAsUsesAnotherCloudId()
{
    QTemporaryDir directory;
    auth_test::Network authNetwork, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &authNetwork,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(sync.configure("https://example.test"));
    authNetwork.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());
    QCOMPARE(auth.syncAccess()->user, kOwnerA);

    const auto source = directory.filePath("first.lingya");
    const auto target = directory.filePath("copy.lingya");
    const auto project = ProjectFactory::createMindmap("Source");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(source, project)));
    cloud.replies << cloudReply(201, kFirstTag, 1) << cloudReply(201, kSecondTag, 1);
    QVERIFY(sync.enable(source, project.id,
                        std::get<FileService::FileStamp>(FileService::stamp(source)).sha256));
    SyncService::Save staged;
    const auto status =
        FileService::save(target, project, [&](const QString &file, const QByteArray &bytes)
                          { staged = sync.prepareSave(file, source, project.id, bytes); });
    QVERIFY(std::holds_alternative<qint64>(status));
    sync.finishSave(staged, true);
    const auto first = sync.binding(source, project.id);
    const auto copy = sync.binding(target, project.id);
    QVERIFY(first && copy);
    QVERIFY(first->remoteId != copy->remoteId);
    QTRY_COMPARE(cloud.sent.size(), 2);
    QVERIFY(cloud.sent.last().request.url().path().endsWith(copy->remoteId));
    QCOMPARE(cloud.sent.last().request.rawHeader("If-None-Match"), QByteArray("*"));
}

void TstSync::refreshTimeoutRetainsAccountAndResumesUpload()
{
    QTemporaryDir directory;
    auth_test::Network login, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &login,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(sync.configure("https://example.test"));
    login.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());
    const auto account = sync.session();
    QSignalSpy signedOut(&auth, &OnlineAuthService::signedOut);
    QSignalSpy errors(&auth, &OnlineAuthService::failed);
    auto rotated = auth_test::session();
    rotated["access_token"] = "fake.rotated.token";
    login.replies << auth_test::Reply{0, {}, QNetworkReply::TimeoutError}
                  << auth_test::good(rotated);
    cloud.replies << auth_test::Reply{401} << cloudReply(201, kFirstTag, 1);

    const auto path = directory.filePath("retry.lingya");
    const auto project = ProjectFactory::createMindmap("Offline");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    const auto digest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
    QVERIFY(sync.enable(path, project.id, digest));
    QTRY_COMPARE(errors.size(), 1);
    QCOMPARE(sync.session(), account);
    QCOMPARE(signedOut.size(), 0);
    QCOMPARE(sync.state(path, project.id, digest), SyncService::State::Pending);

    QTRY_COMPARE(sync.state(path, project.id, digest), SyncService::State::Synced);
    QCOMPARE(cloud.sent.size(), 2);
    QCOMPARE(cloud.sent.first().request.rawHeader("Idempotency-Key"),
             cloud.sent.last().request.rawHeader("Idempotency-Key"));
    QCOMPARE(cloud.sent.last().request.rawHeader("Authorization"),
             QByteArray("Bearer fake.rotated.token"));
    QCOMPARE(signedOut.size(), 0);
}

void TstSync::pausedSavesResumeWithSameBindingAfterRestart()
{
    QTemporaryDir directory;
    auth_test::Network login, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &login,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    login.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());

    auto project = ProjectFactory::createMindmap("First");
    const auto path = directory.filePath("paused.lingya");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    QString remoteId;
    {
        SyncService sync(directory.path(), &auth, nullptr, &cloud);
        QVERIFY(sync.configure("https://example.test"));
        cloud.replies << cloudReply(201, kFirstTag, 1);
        const auto initial = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
        QVERIFY(sync.enable(path, project.id, initial));
        QTRY_COMPARE(sync.state(path, project.id, initial), SyncService::State::Synced);
        remoteId = sync.binding(path, project.id)->remoteId;
        QVERIFY(sync.configure(""));
        QCOMPARE(sync.state(path, project.id, initial), SyncService::State::Paused);

        project.title = "Saved while paused";
        SyncService::Save queued;
        QVERIFY(std::holds_alternative<qint64>(
            FileService::save(path, project, [&](const QString &file, const QByteArray &bytes)
                              { queued = sync.prepareSave(file, path, project.id, bytes); })));
        QVERIFY(!queued.operation.isEmpty());
        sync.finishSave(queued, true);
        QVERIFY(queued.error.isEmpty());
        QTest::qWait(50);
        QCOMPARE(cloud.sent.size(), 1);
    }

    SyncService resumed(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(resumed.paused());
    QVERIFY(resumed.binding(path, project.id)->pending);
    QCOMPARE(resumed.origin(), QUrl("https://example.test"));
    cloud.replies << cloudReply(200, kSecondTag, 2);
    QVERIFY(resumed.configure("https://example.test"));
    const auto newDigest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
    QTRY_COMPARE(resumed.state(path, project.id, newDigest), SyncService::State::Synced);
    QCOMPARE(cloud.sent.size(), 2);
    QVERIFY(cloud.sent.last().request.url().path().endsWith(remoteId));
    QCOMPARE(cloud.sent.last().request.rawHeader("If-Match"), kFirstTag);
    QCOMPARE(SyncStore::digest(cloud.sent.last().bytes), newDigest);
}

void TstSync::failedSaveAsReleasesTargetAndKeepsSource()
{
    QTemporaryDir directory;
    auth_test::Network login, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &login,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    SyncService sync(directory.path(), &auth, nullptr, &cloud);
    QVERIFY(sync.configure("https://example.test"));
    login.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());
    const auto source = directory.filePath("source.lingya");
    const auto target = directory.filePath("retry.lingya");
    const auto project = ProjectFactory::createMindmap("Save As");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(source, project)));
    const auto digest = std::get<FileService::FileStamp>(FileService::stamp(source)).sha256;
    cloud.replies << cloudReply(201, kFirstTag, 1);
    QVERIFY(sync.enable(source, project.id, digest));
    QTRY_COMPARE(sync.state(source, project.id, digest), SyncService::State::Synced);
    const auto original = sync.binding(source, project.id)->remoteId;

    SyncService::Save prepared;
    bool blocked = false;
    auto failed = FileService::save(target, project,
                                    [&](const QString &path, const QByteArray &bytes)
                                    {
                                        prepared =
                                            sync.prepareSave(path, source, project.id, bytes);
                                        blocked = QDir().mkdir(path);
                                    });
    QVERIFY(blocked);
    QVERIFY(!prepared.operation.isEmpty());
    QVERIFY(std::holds_alternative<AppError>(failed));
    sync.finishSave(prepared, false);
    QVERIFY(prepared.error.isEmpty());
    QVERIFY(QDir().rmdir(target));
    QVERIFY(!sync.binding(target, {}));
    QCOMPARE(sync.binding(source, project.id)->remoteId, original);

    cloud.replies << cloudReply(201, kSecondTag, 1);
    QVERIFY(std::holds_alternative<qint64>(
        FileService::save(target, project, [&](const QString &path, const QByteArray &bytes)
                          { prepared = sync.prepareSave(path, source, project.id, bytes); })));
    sync.finishSave(prepared, true);
    const auto saved = sync.binding(target, project.id);
    QVERIFY(saved && saved->remoteId != original);
    QTRY_COMPARE(sync.state(target, project.id, digest), SyncService::State::Synced);
}

void TstSync::sameStoreCanAcquireLockAfterOwnerExits()
{
    QTemporaryDir directory;
    auto first = std::make_unique<SyncStore>(directory.path());
    QVERIFY(first->open());
    SyncStore waiting(directory.path());
    QVERIFY(!waiting.open());
    QVERIFY(waiting.failed());
    first.reset();

    QVERIFY(waiting.open());
    QVERIFY(!waiting.failed());
    QVERIFY(waiting.bind(bindingFor(directory.filePath("now.lingya"), "local")));
}

void TstSync::cloudMutationsPersistWarningAndPauseOldUploads()
{
    QTemporaryDir directory;
    auth_test::Network login, cloud;
    OnlineAuthService auth(directory.path(), nullptr, &login,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    login.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());

    auto project = ProjectFactory::createMindmap("Local content");
    const auto path = directory.filePath("local.lingya");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    const auto digest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
    QByteArray editedDigest;
    {
        SyncService sync(directory.path(), &auth, nullptr, &cloud);
        QVERIFY(sync.configure("https://example.test"));
        cloud.replies << cloudReply(201, kFirstTag, 1);
        QVERIFY(sync.enable(path, project.id, digest));
        QTRY_COMPARE(sync.state(path, project.id, digest), SyncService::State::Synced);
        const auto route =
            QStringLiteral("/v1/projects/") + sync.binding(path, project.id)->remoteId;

        cloud.replies << cloudReply(200, kSecondTag, 2);
        bool restored = false;
        sync.request(*sync.session(), "POST", route + "/restore", {}, "{}",
                     [&](const auto &reply) { restored = reply.ok(); });
        QTRY_VERIFY(restored);
        QCOMPARE(sync.state(path, project.id, digest), SyncService::State::CloudChanged);
        QCOMPARE(std::get<FileService::FileStamp>(FileService::stamp(path)).sha256, digest);
        QCOMPARE(sync.binding(path, project.id)->etag, kFirstTag);

        project.title = "New local content";
        SyncService::Save save;
        QVERIFY(std::holds_alternative<qint64>(
            FileService::save(path, project, [&](const QString &file, const QByteArray &bytes)
                              { save = sync.prepareSave(file, path, project.id, bytes); })));
        sync.finishSave(save, true);
        QVERIFY(!save.operation.isEmpty());
        QVERIFY(sync.binding(path, project.id)->pending);
        editedDigest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;

        cloud.replies << cloudReply(204, "\"34567890-3456-3456-3456-345678901234\"", 2);
        bool deleted = false;
        sync.request(*sync.session(), "DELETE", route, {}, {},
                     [&](const auto &reply) { deleted = reply.ok(); });
        QTRY_VERIFY(deleted);
        QCOMPARE(sync.state(path, project.id, editedDigest), SyncService::State::CloudDeleted);
        QCOMPARE(cloud.sent.size(), 3);
    }

    SyncService reopened(directory.path(), &auth, nullptr, &cloud);
    QCOMPARE(reopened.state(path, project.id, editedDigest), SyncService::State::CloudDeleted);
    QCOMPARE(std::get<FileService::FileStamp>(FileService::stamp(path)).sha256, editedDigest);
    QTest::qWait(50);
    QCOMPARE(cloud.sent.size(), 3);
}

void TstSync::cloudMutationsRequireOwningQueue_data()
{
    QTest::addColumn<QByteArray>("method");
    QTest::addColumn<QString>("suffix");
    QTest::newRow("restore") << QByteArray("POST") << QStringLiteral("/restore");
    QTest::newRow("trash") << QByteArray("DELETE") << QStringLiteral("");
    QTest::newRow("purge") << QByteArray("DELETE") << QStringLiteral("/trash");
}

void TstSync::cloudMutationsRequireOwningQueue()
{
    QFETCH(QByteArray, method);
    QFETCH(QString, suffix);
    QTemporaryDir directory;
    auth_test::Network login, firstCloud, secondCloud;
    OnlineAuthService auth(directory.path(), nullptr, &login,
                           std::make_unique<SessionSecretStore>());
    QVERIFY(auth.configure(kAuth, false));
    login.replies << auth_test::good();
    auth.login("reader@example.com", "fake-password-123", false);
    QTRY_VERIFY(auth.loggedIn());

    const auto project = ProjectFactory::createMindmap("Two instances");
    const auto path = directory.filePath("shared.lingya");
    QVERIFY(std::holds_alternative<qint64>(FileService::save(path, project)));
    const auto digest = std::get<FileService::FileStamp>(FileService::stamp(path)).sha256;
    const bool restoring = method == "POST";
    const auto serverSuccess = cloudReply(restoring ? 200 : 204, kSecondTag, restoring ? 2 : 1);
    const auto expectedState =
        restoring ? SyncService::State::CloudChanged : SyncService::State::CloudDeleted;

    {
        auto owner = std::make_unique<SyncService>(directory.path(), &auth, nullptr, &firstCloud);
        QVERIFY(owner->configure("https://example.test"));
        firstCloud.replies << cloudReply(201, kFirstTag, 1);
        QVERIFY(owner->enable(path, project.id, digest));
        QTRY_COMPARE(owner->state(path, project.id, digest), SyncService::State::Synced);
        const auto route =
            QStringLiteral("/v1/projects/") + owner->binding(path, project.id)->remoteId;
        SyncService other(directory.path(), &auth, nullptr, &secondCloud);
        const auto session = *other.session();
        const SyncService::Headers headers{
            {"If-Match", kFirstTag}, {"Idempotency-Key", "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"}};
        const QByteArray body = restoring ? QByteArray(R"({"revision":1})") : QByteArray();
        std::optional<SyncService::Response> mutation;

        secondCloud.replies << serverSuccess;
        other.request(session, method, route + suffix, headers, body,
                      [&](auto response) { mutation = std::move(response); });
        QTRY_VERIFY(mutation);
        QVERIFY(!mutation->ok());
        QVERIFY(mutation->error.contains(QStringLiteral("窗口")));
        QVERIFY(secondCloud.sent.isEmpty());
        QCOMPARE(owner->state(path, project.id, digest), SyncService::State::Synced);

        secondCloud.replies.clear();
        for (const auto &readRoute : {QStringLiteral("/v1/projects"), route})
        {
            secondCloud.replies << auth_test::Reply{200, "readable"};
            std::optional<SyncService::Response> read;
            other.request(session, "GET", readRoute, {}, {},
                          [&](auto response) { read = std::move(response); });
            QTRY_VERIFY(read && read->ok());
            QCOMPARE(read->content, QByteArray("readable"));
        }
        QCOMPARE(secondCloud.sent.size(), 2);

        owner.reset();
        secondCloud.replies << serverSuccess;
        mutation.reset();
        other.request(session, method, route + suffix, headers, body,
                      [&](auto response) { mutation = std::move(response); });
        QTRY_VERIFY(mutation && mutation->ok());
        QCOMPARE(secondCloud.sent.size(), 3);
        QCOMPARE(other.state(path, project.id, digest), expectedState);
    }

    SyncService reopened(directory.path(), &auth, nullptr, &secondCloud);
    QCOMPARE(reopened.state(path, project.id, digest), expectedState);
    QCOMPARE(std::get<FileService::FileStamp>(FileService::stamp(path)).sha256, digest);
}

QTEST_GUILESS_MAIN(TstSync)
#include "tst_sync.moc"
