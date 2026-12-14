#pragma once

#include "domain/Domain.h"
#include "services/OnlineAuthService.h"
#include "services/SyncStore.h"
#include <QList>
#include <QPair>
#include <QUrl>

namespace lingya
{
class SyncService : public QObject
{
    Q_OBJECT

  public:
    using Headers = QList<QPair<QByteArray, QByteArray>>;
    struct Response
    {
        int status = 0;
        QByteArray content, etag, digest;
        qint64 revision = 0;
        QString error;
        bool quotaFull = false;
        bool ok() const
        {
            return status >= 200 && status < 300 && error.isEmpty();
        }
    };
    using Reply = std::function<void(Response)>;

    explicit SyncService(const QString &profile, OnlineAuthService *auth, QObject *parent = nullptr,
                         QNetworkAccessManager *transport = nullptr);
    QUrl origin() const
    {
        return m_origin;
    }
    bool paused() const
    {
        return m_paused;
    }
    static QUrl normalizedOrigin(const QString &text);
    static QUrl suggestedOrigin();
    bool configure(const QString &origin);
    std::optional<quint64> session() const;

    enum class State
    {
        Local,
        Pending,
        Synced,
        Conflict,
        CloudChanged,
        CloudDeleted,
        Paused,
        LoginRequired,
        NeedsSync,
        QuotaFull
    };
    State state(const QString &path, const ID &localId, const QByteArray &diskDigest);
    std::optional<SyncStore::Binding> binding(const QString &path, const ID &localId);

    struct CloudRef
    {
        QString key;
        QByteArray digest;
    };
    QString cloudSpace() const;
    std::variant<CloudRef, AppError> saveCloud(const Project &project, const CloudRef &previous);
    std::optional<CloudRef> openCloud(quint64 sessionId, const ID &localId, const QString &remoteId,
                                      const Response &response);
    QStringList pendingCloudKeys();
    QByteArray pendingContent(const QString &key);

    struct Save
    {
        QString operation, error;
    };
    Save prepareSave(const QString &path, const QString &previousPath, const ID &localId,
                     const QByteArray &bytes);
    void finishSave(Save &save, bool localWriteSucceeded);
    bool enable(const QString &path, const ID &localId, const QByteArray &expectedDigest);
    bool attachDownload(quint64 session, const QString &path, const ID &localId,
                        const QString &remoteId, const Response &response);
    void retry();
    void request(quint64 session, const QByteArray &method, const QString &route,
                 const Headers &headers, const QByteArray &body, Reply complete);

  signals:
    void stateChanged();

  private:
    struct Call
    {
        quint64 session;
        QUrl endpoint;
        QByteArray method, body;
        Headers headers;
        Reply complete;
        bool refreshed = false;
        bool retried = false;
    };
    QString scope(const OnlineAuthService::SyncAccess &access) const;
    bool openStore();
    void send(Call call, const QByteArray &token);
    void awaitRefresh(Call call);
    void finishRefresh(bool ok);
    void dispatchUpload();
    void uploadResult(const SyncStore::Upload &upload, const Response &reply);
    void recordSuccessfulMutation(const Call &call, const OnlineAuthService::SyncAccess &access,
                                  const Response &response);
    void scheduleWork();
    static bool strongEtag(const QByteArray &tag);

    QString m_profile;
    OnlineAuthService *m_auth;
    SyncStore m_store;
    QUrl m_origin;
    QNetworkAccessManager *m_network;
    QTimer m_retry, m_refreshDeadline;
    QList<Call> m_waiting;
    int m_backoff = 1000;
    bool m_uploading = false;
    bool m_requireLogin = false;
    bool m_paused = false;
};
} // namespace lingya
