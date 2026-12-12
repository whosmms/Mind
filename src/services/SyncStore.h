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
    struct Binding
    {
        QString scope, path, localId, remoteId;
        QByteArray etag, lastDigest;
        qint64 revision = 0;
        bool conflict = false;
        bool blocked = false;
        bool pending = false;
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
    QString prepare(const Binding &binding, const QString &targetPath, const QByteArray &content);
    bool finish(const QString &operation, bool saved);
    bool recover();
    std::optional<Upload> claim(const QString &scope);
    bool acknowledge(const Upload &upload, const QByteArray &etag, qint64 revision);
    bool pause(const Upload &upload, bool conflict);
    bool retryBlocked(const QString &scope);

  private:
    QString m_directory, m_connection;
    QLockFile m_lock;
    QSqlDatabase m_db;
    bool m_ready = false;
    bool m_failed = false;
};
} // namespace lingya
