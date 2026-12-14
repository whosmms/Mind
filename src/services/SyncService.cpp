#include "services/SyncService.h"

#include "domain/Domain.h"
#include "domain/Limits.h"
#include "services/FileService.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>
#include <memory>
#include <utility>

namespace lingya
{
namespace
{
QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString settingsPath(const QString &profile)
{
    return QDir(profile).filePath("sync-settings.ini");
}

QString projectRoute(const QString &id)
{
    return QStringLiteral("/v1/projects/") + id;
}

struct RemoteMutation
{
    QString projectId;
    SyncStore::RemoteState state;
};

std::optional<RemoteMutation> remoteMutation(const QByteArray &method, const QString &path)
{
    if (method != "POST" && method != "DELETE")
        return {};
    const auto parts = path.split('/', Qt::SkipEmptyParts);
    if (parts.size() < 3 || parts[0] != "v1" || parts[1] != "projects")
        return {};
    const QUuid id(parts[2]);
    if (id.isNull())
        return {};
    if (method == "POST" && parts.size() == 4 && parts[3] == "restore")
        return RemoteMutation{id.toString(QUuid::WithoutBraces), SyncStore::RemoteState::Changed};
    if (method == "DELETE" && (parts.size() == 3 || (parts.size() == 4 && parts[3] == "trash")))
        return RemoteMutation{id.toString(QUuid::WithoutBraces), SyncStore::RemoteState::Deleted};
    return {};
}
} // namespace

SyncService::SyncService(const QString &profile, OnlineAuthService *auth, QObject *parent,
                         QNetworkAccessManager *transport)
    : QObject(parent), m_profile(profile), m_auth(auth), m_store(QDir(profile).filePath("sync")),
      m_network(transport ? transport : new QNetworkAccessManager(this))
{
    const auto readSettings = [this]
    {
        QSettings settings(settingsPath(m_profile), QSettings::IniFormat);
        m_origin = normalizedOrigin(settings.value("origin").toString());
        m_paused = settings.value("paused", false).toBool();
        // 未指定源站时只对随包认证项目启用默认地址，不能把自建项目的令牌发往南京。
        if (!settings.contains("origin") && settings.status() == QSettings::NoError &&
            m_auth->usesBundledProject())
            m_origin = suggestedOrigin();
    };
    readSettings();
    connect(auth, &OnlineAuthService::configurationChanged, this, readSettings);
    m_retry.setSingleShot(true);
    m_refreshDeadline.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &SyncService::dispatchUpload);
    connect(&m_refreshDeadline, &QTimer::timeout, this, [this] { finishRefresh(false); });
    connect(auth, &OnlineAuthService::signedIn, this,
            [this]
            {
                m_requireLogin = false;
                finishRefresh(true);
                scheduleWork();
                emit stateChanged();
            });
    connect(auth, &OnlineAuthService::signedOut, this,
            [this]
            {
                finishRefresh(false);
                emit stateChanged();
            });
    scheduleWork();
}

QUrl SyncService::suggestedOrigin()
{
    return QUrl(QStringLiteral("https://175.27.233.210"));
}

QUrl SyncService::normalizedOrigin(const QString &text)
{
    auto url = QUrl(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.authority().contains('@') || url.hasQuery() ||
        url.hasFragment() || (!url.path().isEmpty() && url.path() != "/"))
        return {};
    url.setPath({});
    if (url.port() == 443)
        url.setPort(-1);
    return url;
}

bool SyncService::configure(const QString &text)
{
    const bool pause = text.trimmed().isEmpty();
    const auto url = pause ? m_origin : normalizedOrigin(text);
    if (url.isEmpty() && !pause)
        return false;
    QSettings settings(settingsPath(m_profile), QSettings::IniFormat);
    // 暂停不应把自动匹配的地址写成用户对所有账号项目的显式选择。
    if (!pause)
        settings.setValue("origin", url.toString());
    settings.setValue("paused", pause);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    if (m_origin != url || m_paused != pause)
    {
        const bool changedOrigin = m_origin != url;
        m_origin = url;
        m_paused = pause;
        if (changedOrigin)
            m_requireLogin = false;
        finishRefresh(false);
        m_retry.stop();
        m_backoff = 1000;
        scheduleWork();
        emit stateChanged();
    }
    return true;
}

std::optional<quint64> SyncService::session() const
{
    const auto access = m_auth->syncAccess();
    return access && !m_origin.isEmpty() ? std::optional<quint64>(access->session) : std::nullopt;
}

QString SyncService::scope(const OnlineAuthService::SyncAccess &access) const
{
    return access.issuer + '\n' + access.user + '\n' + m_origin.toString(QUrl::FullyEncoded);
}

bool SyncService::openStore()
{
    return m_store.open();
}

std::optional<SyncStore::Binding> SyncService::binding(const QString &path, const ID &localId)
{
    const auto access = m_auth->syncAccess();
    if (path.isEmpty() ||
        ((!access || m_origin.isEmpty()) && !m_store.available() &&
         !QFileInfo::exists(QDir(m_profile).filePath("sync/sync.sqlite3"))) ||
        !openStore())
        return {};
    return m_store.binding(path, localId, access ? scope(*access) : QString());
}

SyncService::State SyncService::state(const QString &path, const ID &id,
                                      const QByteArray &diskDigest)
{
    const auto bind = binding(path, id);
    if (!bind)
        return State::Local;
    if (bind->remoteState == SyncStore::RemoteState::Deleted)
        return State::CloudDeleted;
    if (bind->remoteState == SyncStore::RemoteState::Changed)
        return State::CloudChanged;
    if (bind->conflict)
        return State::Conflict;
    if (m_paused)
        return State::Paused;
    if (!session() || m_requireLogin)
        return State::LoginRequired;
    if (bind->quotaFull)
        return State::QuotaFull;
    if (bind->blocked || (!diskDigest.isEmpty() && bind->lastDigest != diskDigest))
        return State::NeedsSync;
    return bind->pending ? State::Pending : State::Synced;
}

QString SyncService::cloudSpace() const
{
    const auto access = m_auth->syncAccess();
    if (!access || m_origin.isEmpty())
        return {};
    return "cloud:" + QString::fromLatin1(SyncStore::digest(scope(*access).toUtf8())) + "/";
}

std::variant<SyncService::CloudRef, AppError> SyncService::saveCloud(const Project &project,
                                                                     const CloudRef &previous)
{
    const auto access = m_auth->syncAccess();
    const auto space = cloudSpace();
    const bool create = previous.key.isEmpty();
    if (!access || space.isEmpty() || (!create && !previous.key.startsWith(space)))
        return AppError{"INVALID_ARGUMENT", QStringLiteral("请使用此工程原来的账号和云服务保存。")};
    const auto encoded = FileService::encode(project);
    if (const auto *error = std::get_if<AppError>(&encoded))
        return *error;
    if (!openStore())
        return AppError{"FILE_WRITE_FAILED",
                        QStringLiteral("同步队列不可用，请检查其他窗口或导出副本。")};
    const auto &bytes = std::get<QByteArray>(encoded);
    const auto hash = SyncStore::digest(bytes);
    SyncStore::Binding target;
    if (create)
    {
        target.scope = scope(*access);
        target.localId = project.id;
        target.remoteId = uuid();
        target.path = space + target.remoteId;
    }
    else
    {
        const auto bound = m_store.binding(previous.key, project.id, scope(*access));
        if (!bound || bound->conflict || bound->lastDigest != previous.digest)
            return AppError{"EXTERNAL_MODIFICATION",
                            QStringLiteral("云端版本已变化，请保留当前内容并另存为云端副本。")};
        if (bound->lastDigest == hash)
            return previous;
        target = *bound;
    }
    if (!m_store.queueCloud(target, bytes, create))
        return AppError{"FILE_WRITE_FAILED", QStringLiteral("登记云端保存失败，当前修改仍保留。")};
    scheduleWork();
    return CloudRef{target.path, hash};
}

std::optional<SyncService::CloudRef> SyncService::openCloud(quint64 sessionId, const ID &localId,
                                                            const QString &remoteId,
                                                            const Response &response)
{
    const auto access = m_auth->syncAccess();
    const QUuid id(remoteId);
    if (!access || access->session != sessionId || m_origin.isEmpty() || id.isNull() ||
        !response.ok() || !strongEtag(response.etag) || response.revision < 1 ||
        response.digest != SyncStore::digest(response.content) || !openStore())
        return {};
    SyncStore::Binding value;
    value.scope = scope(*access);
    value.remoteId = id.toString(QUuid::WithoutBraces);
    value.path = cloudSpace() + value.remoteId;
    value.localId = localId;
    value.etag = response.etag;
    value.revision = response.revision;
    value.lastDigest = response.digest;
    if (!m_store.openCloud(value))
        return {};
    return CloudRef{value.path, value.lastDigest};
}

QStringList SyncService::pendingCloudKeys()
{
    const auto access = m_auth->syncAccess();
    return access && !m_origin.isEmpty() && openStore() ? m_store.pendingCloudKeys(scope(*access))
                                                        : QStringList{};
}

QByteArray SyncService::pendingContent(const QString &key)
{
    const auto access = m_auth->syncAccess();
    return access && !m_origin.isEmpty() && key.startsWith(cloudSpace()) && openStore()
               ? m_store.pendingContent(scope(*access), key)
               : QByteArray();
}

SyncService::Save SyncService::prepareSave(const QString &path, const QString &previousPath,
                                           const ID &localId, const QByteArray &bytes)
{
    auto target = binding(path, localId);
    if (!target && SyncStore::pathKey(path) != SyncStore::pathKey(previousPath))
    {
        // 只有从已绑定工程另存时才继承启用状态。目标路径获得独立的云端编号。
        if (const auto previous = binding(previousPath, localId))
        {
            SyncStore::Binding copy;
            copy.scope = previous->scope;
            copy.path = path;
            copy.localId = localId;
            copy.remoteId = uuid();
            const auto operation = m_store.prepareNew(copy, path, bytes);
            if (operation.isEmpty())
                return {{}, QStringLiteral("无法为另存副本建立独立的云端绑定")};
            return {operation, {}};
        }
    }
    if (!target)
        return m_store.failed() ? Save{{}, QStringLiteral("本机同步记录暂时不可写")} : Save{};
    if (target->lastDigest == SyncStore::digest(bytes))
        return {};
    const auto operation = m_store.prepare(*target, path, bytes);
    if (operation.isEmpty())
        return {{}, QStringLiteral("无法登记待同步的工程内容")};
    return {operation, {}};
}

void SyncService::finishSave(Save &save, bool localWriteSucceeded)
{
    if (!save.operation.isEmpty() && !m_store.finish(save.operation, localWriteSucceeded))
        save.error = QStringLiteral("未能确认同步任务，可重新打开程序或补同步");
    if (localWriteSucceeded && !save.operation.isEmpty() && save.error.isEmpty())
        scheduleWork();
}

bool SyncService::enable(const QString &path, const ID &localId, const QByteArray &expectedDigest)
{
    const auto access = m_auth->syncAccess();
    if (!access || m_origin.isEmpty() || path.isEmpty() || expectedDigest.isEmpty() || !openStore())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto bytes = file.read(Limits::kMaxFileBytes + 1);
    const auto hash = SyncStore::digest(bytes);
    if (file.error() != QFile::NoError || bytes.size() > Limits::kMaxFileBytes ||
        hash != expectedDigest)
        return false;
    const auto decoded = FileService::decode(bytes);
    const auto *project = std::get_if<Project>(&decoded);
    if (!project || project->id != localId)
        return false;
    auto target = binding(path, localId);
    if (!target)
    {
        SyncStore::Binding fresh;
        fresh.scope = scope(*access);
        fresh.path = path;
        fresh.localId = localId;
        fresh.remoteId = uuid();
        if (!m_store.bind(fresh))
            return false;
        target = fresh;
    }
    if (target->lastDigest != hash)
    {
        const auto operation = m_store.prepare(*target, path, bytes);
        if (operation.isEmpty() || !m_store.finish(operation, true))
            return false;
    }
    if (!m_store.retryBlocked(target->scope))
        return false;
    scheduleWork();
    emit stateChanged();
    return true;
}

bool SyncService::attachDownload(quint64 sessionId, const QString &path, const ID &localId,
                                 const QString &remoteId, const Response &response)
{
    const auto access = m_auth->syncAccess();
    if (!access || access->session != sessionId || !strongEtag(response.etag) ||
        response.revision < 1 || !openStore())
        return false;
    SyncStore::Binding value;
    value.scope = scope(*access);
    value.path = path;
    value.localId = localId;
    value.remoteId = remoteId;
    value.etag = response.etag;
    value.revision = response.revision;
    value.lastDigest = response.digest;
    return m_store.bind(value);
}

bool SyncService::strongEtag(const QByteArray &tag)
{
    static const QRegularExpression pattern(
        QStringLiteral(R"re(^"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}"$)re"));
    return pattern.match(QString::fromLatin1(tag)).hasMatch();
}

void SyncService::request(quint64 sessionId, const QByteArray &method, const QString &route,
                          const Headers &headers, const QByteArray &body, Reply complete)
{
    if (m_paused)
    {
        Response response;
        response.error = QStringLiteral("云同步已暂停");
        complete(std::move(response));
        return;
    }
    const auto access = m_auth->syncAccess();
    const auto relative = QUrl(route, QUrl::StrictMode);
    if (m_origin.isEmpty() || !access || access->session != sessionId || !relative.isRelative() ||
        !relative.authority().isEmpty() || relative.hasFragment() ||
        !relative.path().startsWith("/v1/projects") || relative.path().contains(".."))
    {
        Response error;
        error.error = QStringLiteral("请先登录并配置云同步服务");
        complete(std::move(error));
        return;
    }
    // 云端变更回执必须登记到本机队列。同步库持锁到服务销毁，覆盖请求及重试。
    if (remoteMutation(method, relative.path()) && !openStore())
    {
        Response error;
        error.error = QStringLiteral(
            "无法取得本机同步库的独占锁。若另一个窗口持有同步库，请在那个窗口操作。");
        complete(std::move(error));
        return;
    }
    Call call{sessionId, m_origin.resolved(relative), method, body, headers, std::move(complete)};
    if (access->bearer.isEmpty())
        awaitRefresh(std::move(call));
    else
        send(std::move(call), access->bearer);
}

void SyncService::send(Call call, const QByteArray &token)
{
    if (m_paused)
    {
        Response response;
        response.error = QStringLiteral("云同步已暂停");
        call.complete(std::move(response));
        return;
    }
    QNetworkRequest request(call.endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(20000);
    for (const auto &header : call.headers)
        request.setRawHeader(header.first, header.second);
    request.setRawHeader("Authorization", "Bearer " + token);
    auto *reply = m_network->sendCustomRequest(request, call.method, call.body);
    reply->setReadBufferSize(64 * 1024);
    struct Accumulator
    {
        QByteArray bytes;
        bool tooLarge = false;
    };
    auto buffer = std::make_shared<Accumulator>();
    const auto consume = [reply, buffer]
    {
        if (buffer->tooLarge)
            return;
        auto chunk = reply->readAll();
        if (chunk.size() > Limits::kMaxFileBytes - buffer->bytes.size())
        {
            buffer->tooLarge = true;
            reply->abort();
        }
        else
            buffer->bytes += chunk;
    };
    connect(reply, &QIODevice::readyRead, this, consume);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, token, call = std::move(call), buffer, consume]() mutable
            {
                if (!reply->isOpen())
                    buffer->bytes.clear();
                else if (!buffer->tooLarge)
                    consume();
                const auto status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                Response response;
                response.status = status;
                response.etag = reply->rawHeader("ETag");
                response.digest = reply->rawHeader("X-Content-SHA256");
                response.revision = reply->rawHeader("X-Lingya-Revision").toLongLong();
                response.quotaFull =
                    status == 413 && reply->rawHeader("X-Lingya-Error") == "quota-exceeded";
                response.content = std::move(buffer->bytes);
                const bool broken = reply->error() != QNetworkReply::NoError;
                reply->deleteLater();
                const auto access = m_auth->syncAccess();
                if (!access || access->session != call.session ||
                    normalizedOrigin(
                        call.endpoint.adjusted(QUrl::RemovePath | QUrl::RemoveQuery).toString()) !=
                        m_origin)
                    response.error = QStringLiteral("云同步账号或服务已切换");
                else if (status == 401 && !call.refreshed)
                {
                    call.refreshed = true;
                    if (!access->bearer.isEmpty() && access->bearer != token)
                        send(std::move(call), access->bearer);
                    else
                        awaitRefresh(std::move(call));
                    return;
                }
                else if (buffer->tooLarge)
                    response.error = QStringLiteral("云端响应超过工程大小上限");
                else if (broken && (status == 0 || (status >= 200 && status < 300)))
                {
                    response.status = 0;
                    response.error = QStringLiteral("云端连接中断，将保留本机内容");
                }
                else if (status == 401)
                {
                    m_requireLogin = true;
                    response.error = QStringLiteral("云同步需要重新登录");
                    emit stateChanged();
                }
                else if (status == 412)
                    response.error = QStringLiteral("云端版本已更新或删除，请检查冲突");
                else if (response.quotaFull)
                    response.error =
                        QStringLiteral("云端配额已满。回收站版本仍占空间，可永久清空后补同步。");
                else if (!(status >= 200 && status < 300) && status != 304)
                    response.error = QStringLiteral("云同步服务返回错误（%1）").arg(status);
                if (!call.retried && (call.method == "POST" || call.method == "DELETE") &&
                    (response.status == 0 || status == 408 || status == 429 || status >= 500) &&
                    access && access->session == call.session &&
                    normalizedOrigin(
                        call.endpoint.adjusted(QUrl::RemovePath | QUrl::RemoveQuery).toString()) ==
                        m_origin)
                {
                    call.retried = true;
                    QTimer::singleShot(
                        1000, this,
                        [this, call = std::move(call)]() mutable
                        {
                            const auto fresh = m_auth->syncAccess();
                            if (!fresh || fresh->session != call.session ||
                                normalizedOrigin(
                                    call.endpoint.adjusted(QUrl::RemovePath | QUrl::RemoveQuery)
                                        .toString()) != m_origin)
                            {
                                Response stopped;
                                stopped.error = QStringLiteral("云同步账号或服务已切换");
                                call.complete(std::move(stopped));
                            }
                            else if (fresh->bearer.isEmpty())
                                awaitRefresh(std::move(call));
                            else
                                send(std::move(call), fresh->bearer);
                        });
                    return;
                }
                if (response.ok() && access)
                    recordSuccessfulMutation(call, *access, response);
                call.complete(std::move(response));
            });
    // 传输超时覆盖无数据时段，额外限制单次请求的总时长。
    QTimer::singleShot(60000, reply,
                       [reply]
                       {
                           if (reply->isRunning())
                               reply->abort();
                       });
}

void SyncService::awaitRefresh(Call call)
{
    m_waiting.append(std::move(call));
    if (m_refreshDeadline.isActive())
        return;
    m_refreshDeadline.start(30000);
    if (!m_auth->refreshForSync())
        finishRefresh(false);
}

void SyncService::finishRefresh(bool ok)
{
    m_refreshDeadline.stop();
    const auto waiting = std::exchange(m_waiting, QList<Call>{});
    const auto access = m_auth->syncAccess();
    for (auto call : waiting)
    {
        const bool sameSession = access && call.session == access->session;
        if (ok && sameSession && !access->bearer.isEmpty())
            send(std::move(call), access->bearer);
        else
        {
            Response error;
            if (sameSession)
                error.error = QStringLiteral("刷新登录凭据暂不可用，已保留待同步内容");
            else
            {
                error.status = 401;
                error.error = QStringLiteral("云同步需要重新登录");
            }
            call.complete(std::move(error));
        }
    }
}

void SyncService::scheduleWork()
{
    if (!m_paused && !m_retry.isActive() && !m_uploading)
        m_retry.start(0);
}

void SyncService::dispatchUpload()
{
    const auto access = m_auth->syncAccess();
    if (m_paused || m_uploading || m_requireLogin || !access || m_origin.isEmpty() || !openStore())
        return;
    const auto upload = m_store.claim(scope(*access));
    if (!upload)
        return;
    if (SyncStore::digest(upload->content) != upload->digest)
    {
        m_store.pause(*upload, false);
        emit stateChanged();
        scheduleWork();
        return;
    }
    m_uploading = true;
    Headers headers{{"Idempotency-Key", upload->operation.toLatin1()},
                    {"Content-Type", "application/octet-stream"}};
    if (upload->base.isEmpty())
        headers.append(qMakePair(QByteArray("If-None-Match"), QByteArray("*")));
    else
        headers.append(qMakePair(QByteArray("If-Match"), upload->base));
    request(access->session, "PUT", projectRoute(upload->remoteId), headers, upload->content,
            [this, job = *upload, origin = m_origin, sessionId = access->session](Response response)
            {
                m_uploading = false;
                if (m_origin == origin && session() == sessionId)
                    uploadResult(job, response);
                else
                    scheduleWork();
            });
}

void SyncService::uploadResult(const SyncStore::Upload &upload, const Response &reply)
{
    bool advanced = false;
    if (reply.ok() && strongEtag(reply.etag) && reply.revision > 0)
        advanced = m_store.acknowledge(upload, reply.etag, reply.revision);
    else if (reply.status == 412 || reply.status == 404)
        advanced = m_store.pause(upload, true);
    else if (reply.status == 401)
        m_requireLogin = true;
    else if (reply.status >= 300 && reply.status < 500 && reply.status != 408 &&
             reply.status != 429)
        advanced = m_store.pause(upload, false, reply.quotaFull);

    emit stateChanged();
    if (advanced)
    {
        m_backoff = 1000;
        scheduleWork();
    }
    else if (!m_requireLogin)
    {
        m_retry.start(m_backoff);
        m_backoff = qMin(60000, m_backoff * 2);
    }
}

void SyncService::recordSuccessfulMutation(const Call &call,
                                           const OnlineAuthService::SyncAccess &access,
                                           const Response &response)
{
    const auto mutation = remoteMutation(call.method, call.endpoint.path());
    if (mutation && strongEtag(response.etag) && response.revision > 0 &&
        m_store.recordRemoteChange(scope(access), mutation->projectId, mutation->state,
                                   response.etag, response.revision))
        emit stateChanged();
}

void SyncService::retry()
{
    if (const auto access = m_auth->syncAccess(); access && !m_origin.isEmpty() && openStore())
    {
        m_store.recover();
        m_store.retryBlocked(scope(*access));
        m_retry.stop();
        m_backoff = 1000;
        m_requireLogin = false;
        if (!m_paused && access->bearer.isEmpty() && !m_auth->busy())
            m_auth->restore();
        scheduleWork();
        emit stateChanged();
    }
}
} // namespace lingya
