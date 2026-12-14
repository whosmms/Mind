#pragma once

#include <QByteArray>
#include <QLockFile>
#include <QSqlDatabase>
#include <QString>
#include <optional>

namespace lingya
{
class SyncStore
{
  public:
    enum class RemoteState
    {
        Current,
        Changed,
        Deleted
    };

    struct Binding
    {
        QString scope, path, localId, remoteId;
        QByteArray etag, lastDigest;
        qint64 revision = 0;
        bool conflict = false;
        bool blocked = false;
        bool pending = false;
        RemoteState remoteState = RemoteState::Current;
        bool quotaFull = false;
    };

    struct Upload
    {
        qint64 sequence = 0;
        QString scope, path, remoteId, operation;
        QByteArray content, digest, base;
    };

    explicit SyncStore(const QString &directory);
    ~SyncStore();
    bool open();
    bool available() const
    {
        return m_ready;
    }
    bool failed() const
    {
        return m_failed;
    }
    static QString pathKey(const QString &path);
    static QByteArray digest(const QByteArray &bytes);
    std::optional<Binding> binding(const QString &path, const QString &localId,
                                   const QString &scope = {});
    bool bind(const Binding &value);
    bool queueCloud(const Binding &value, const QByteArray &bytes, bool create);
    bool openCloud(const Binding &value);
    QStringList pendingCloudKeys(const QString &scope);
    QByteArray pendingContent(const QString &scope, const QString &key);
    QString prepare(const Binding &binding, const QString &targetPath, const QByteArray &content);
    QString prepareNew(const Binding &binding, const QString &targetPath,
                       const QByteArray &content);
    bool finish(const QString &operation, bool saved);
    bool recover();
    std::optional<Upload> claim(const QString &scope);
    bool acknowledge(const Upload &upload, const QByteArray &etag, qint64 revision);
    bool pause(const Upload &upload, bool conflict, bool quotaFull = false);
    bool recordRemoteChange(const QString &scope, const QString &remoteId, RemoteState state,
                            const QByteArray &etag, qint64 revision);
    bool retryBlocked(const QString &scope);

  private:
    bool openDatabase();
    QString insertPrepared(const Binding &binding, const QString &targetPath,
                           const QByteArray &content, bool provisional);
    bool removeMissingLegacyBindings();
    QString m_directory, m_connection;
    QLockFile m_lock;
    QSqlDatabase m_db;
    bool m_ready = false;
    bool m_failed = false;
};
} // namespace lingya
