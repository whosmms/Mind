#include "services/SyncStore.h"

#include "domain/Limits.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <QVector>

namespace lingya
{
namespace
{
QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool statement(QSqlQuery &query, const QString &sql, const QVariantList &args)
{
    if (!query.prepare(sql))
        return false;
    for (const auto &arg : args)
        query.addBindValue(arg);
    return query.exec();
}

QByteArray sqlBytes(const QByteArray &value)
{
    return value.isNull() ? QByteArray("") : value;
}

bool ensureColumn(QSqlQuery &query, const QString &table, const QString &column)
{
    if (!query.exec("PRAGMA table_info(" + table + ")"))
        return false;
    while (query.next())
        if (query.value(1).toString() == column)
        {
            query.finish();
            return true;
        }
    query.finish();
    return query.exec("ALTER TABLE " + table + " ADD COLUMN " + column +
                      " INTEGER NOT NULL DEFAULT 0");
}
} // namespace

SyncStore::SyncStore(const QString &directory)
    : m_directory(directory), m_connection(uuid()), m_lock(QDir(directory).filePath("sync.lock"))
{
    m_lock.setStaleLockTime(0);
}

SyncStore::~SyncStore()
{
    m_db = {};
    QSqlDatabase::removeDatabase(m_connection);
}

bool SyncStore::open()
{
    if (m_ready)
        return true;
    m_failed = true;
    if (!QDir().mkpath(m_directory) || !m_lock.tryLock())
        return false;
    if (openDatabase())
    {
        m_failed = false;
        return true;
    }
    m_ready = false;
    m_db = {};
    QSqlDatabase::removeDatabase(m_connection);
    m_lock.unlock();
    return false;
}

bool SyncStore::openDatabase()
{
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_connection);
    m_db.setDatabaseName(QDir(m_directory).filePath("sync.sqlite3"));
    m_db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
    if (!m_db.open())
        return false;
    QSqlQuery query(m_db);
    if (!query.exec("PRAGMA journal_mode=WAL") || !query.next() ||
        query.value(0).toString() != "wal")
        return false;
    query.finish();
    if (!query.exec("PRAGMA synchronous=FULL") || !query.exec("PRAGMA foreign_keys=ON") ||
        !query.exec("CREATE TABLE IF NOT EXISTS bindings ("
                    "scope TEXT NOT NULL, path TEXT NOT NULL, local_id TEXT NOT NULL,"
                    "remote_id TEXT NOT NULL, etag BLOB NOT NULL, revision INTEGER NOT NULL,"
                    "last_digest BLOB NOT NULL, conflict INTEGER NOT NULL DEFAULT 0,"
                    "blocked INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(scope,path),"
                    "UNIQUE(scope,remote_id))") ||
        !query.exec(
            "CREATE TABLE IF NOT EXISTS uploads ("
            "seq INTEGER PRIMARY KEY AUTOINCREMENT, scope TEXT NOT NULL, path TEXT NOT NULL,"
            "operation TEXT NOT NULL UNIQUE, target_path TEXT NOT NULL,"
            "content BLOB NOT NULL, digest BLOB NOT NULL,"
            "base BLOB NOT NULL, state TEXT NOT NULL CHECK(state IN "
            "('prepared','queued','sending')),"
            "FOREIGN KEY(scope,path) REFERENCES bindings(scope,path))") ||
        !query.exec("CREATE INDEX IF NOT EXISTS uploads_binding ON uploads(scope,path,seq)") ||
        !ensureColumn(query, "bindings", "remote_state") ||
        !ensureColumn(query, "uploads", "provisional_binding"))
        return false;
    m_ready = true;
    return recover() && removeMissingLegacyBindings();
}

QString SyncStore::pathKey(const QString &path)
{
    if (path.startsWith("cloud:"))
        return path;
    if (path.isEmpty())
        return {};
    const QFileInfo file(path);
    const auto parent = QFileInfo(file.absolutePath()).canonicalFilePath();
    auto key = QDir(parent.isEmpty() ? file.absolutePath() : parent).filePath(file.fileName());
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}

QByteArray SyncStore::digest(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

std::optional<SyncStore::Binding> SyncStore::binding(const QString &path, const QString &localId,
                                                     const QString &scope)
{
    QSqlQuery q(m_db);
    if (!m_ready ||
        !statement(q,
                   "SELECT b.scope,b.path,b.local_id,b.remote_id,b.etag,b.last_digest,"
                   "b.revision,b.conflict,b.blocked,EXISTS(SELECT 1 FROM uploads u"
                   " WHERE u.scope=b.scope AND u.path=b.path),b.remote_state"
                   " FROM bindings b WHERE b.path=? AND (?='' OR b.local_id=?)"
                   " AND (?='' OR b.scope=?) LIMIT 2",
                   {pathKey(path), localId.isEmpty() ? QStringLiteral("") : localId,
                    localId.isEmpty() ? QStringLiteral("") : localId,
                    scope.isEmpty() ? QStringLiteral("") : scope,
                    scope.isEmpty() ? QStringLiteral("") : scope}) ||
        !q.next())
        return {};
    Binding result{q.value(0).toString(),
                   q.value(1).toString(),
                   q.value(2).toString(),
                   q.value(3).toString(),
                   q.value(4).toByteArray(),
                   q.value(5).toByteArray(),
                   q.value(6).toLongLong(),
                   q.value(7).toBool(),
                   q.value(8).toBool(),
                   q.value(9).toBool(),
                   static_cast<RemoteState>(q.value(10).toInt()),
                   q.value(8).toInt() == 2};
    return !localId.isEmpty() && q.next() ? std::nullopt : std::optional<Binding>(result);
}

bool SyncStore::bind(const Binding &value)
{
    QSqlQuery q(m_db);
    return m_ready && !value.scope.isEmpty() && !value.path.isEmpty() && !value.localId.isEmpty() &&
           !QUuid(value.remoteId).isNull() &&
           statement(q,
                     "INSERT INTO bindings(scope,path,local_id,remote_id,etag,revision,last_digest)"
                     " VALUES(?,?,?,?,?,?,?)",
                     {value.scope, pathKey(value.path), value.localId, value.remoteId,
                      sqlBytes(value.etag), value.revision, sqlBytes(value.lastDigest)});
}

bool SyncStore::queueCloud(const Binding &value, const QByteArray &bytes, bool create)
{
    if (!m_ready || !value.path.startsWith("cloud:") || bytes.isEmpty() ||
        bytes.size() > Limits::kMaxFileBytes || !m_db.transaction())
        return false;
    // 纯云端工程没有磁盘写入阶段。绑定、基线比较和入队必须一同提交或回滚。
    QSqlQuery q(m_db);
    const auto hash = digest(bytes);
    const bool ok = (!create || bind(value)) &&
                    statement(q,
                              "UPDATE bindings SET last_digest=? WHERE scope=? AND path=?"
                              " AND local_id=? AND remote_id=? AND last_digest=? AND conflict=0",
                              {hash, value.scope, value.path, value.localId, value.remoteId,
                               sqlBytes(value.lastDigest)}) &&
                    q.numRowsAffected() == 1 &&
                    statement(q,
                              "INSERT INTO uploads(scope,path,operation,target_path,content,"
                              "digest,base,state) VALUES(?,?,?,?,?,?,?,'queued')",
                              {value.scope, value.path, uuid(), QStringLiteral(""), bytes, hash,
                               sqlBytes(value.etag)});
    if (ok && m_db.commit())
        return true;
    m_db.rollback();
    return false;
}

bool SyncStore::openCloud(const Binding &value)
{
    if (!m_ready || !value.path.startsWith("cloud:") || value.revision < 1)
        return false;
    // 用户从云端重新打开时，已结清的旧绑定转为云标识，旧文件保持原样。
    // 旧绑定有待传任务或冲突时不切换，避免孤立本机待传内容。
    QSqlQuery q(m_db);
    return statement(
               q,
               "INSERT INTO bindings(scope,path,local_id,remote_id,etag,revision,last_digest)"
               " VALUES(?,?,?,?,?,?,?) ON CONFLICT(scope,remote_id) DO UPDATE SET"
               " path=excluded.path,etag=excluded.etag,revision=excluded.revision,"
               " last_digest=excluded.last_digest,conflict=0,blocked=0,remote_state=0"
               " WHERE (bindings.path=excluded.path OR (bindings.path NOT LIKE 'cloud:%'"
               " AND bindings.conflict=0 AND bindings.blocked=0))"
               " AND bindings.local_id=excluded.local_id AND (bindings.revision<excluded.revision"
               " OR (bindings.revision=excluded.revision AND bindings.etag=excluded.etag"
               " AND bindings.last_digest=excluded.last_digest AND bindings.remote_state=0))"
               " AND NOT EXISTS(SELECT 1 FROM uploads WHERE scope=excluded.scope"
               " AND path=bindings.path)",
               {value.scope, value.path, value.localId, value.remoteId, value.etag, value.revision,
                value.lastDigest}) &&
           q.numRowsAffected() == 1;
}

QStringList SyncStore::pendingCloudKeys(const QString &scope)
{
    QStringList keys;
    QSqlQuery q(m_db);
    if (m_ready && statement(q,
                             "SELECT path FROM uploads WHERE scope=? AND path LIKE 'cloud:%'"
                             " GROUP BY path ORDER BY MAX(seq) DESC",
                             {scope}))
        while (q.next())
            keys.append(q.value(0).toString());
    return keys;
}

QByteArray SyncStore::pendingContent(const QString &scope, const QString &key)
{
    QSqlQuery q(m_db);
    if (!m_ready || !key.startsWith("cloud:") ||
        !statement(q,
                   "SELECT content,digest FROM uploads WHERE scope=? AND path=?"
                   " ORDER BY seq DESC LIMIT 1",
                   {scope, key}) ||
        !q.next())
        return {};
    const auto bytes = q.value(0).toByteArray();
    return digest(bytes) == q.value(1).toByteArray() ? bytes : QByteArray();
}

QString SyncStore::prepare(const Binding &binding, const QString &targetPath,
                           const QByteArray &content)
{
    return insertPrepared(binding, targetPath, content, false);
}

QString SyncStore::prepareNew(const Binding &binding, const QString &targetPath,
                              const QByteArray &content)
{
    if (!m_ready || !m_db.transaction())
        return {};
    const auto operation =
        bind(binding) ? insertPrepared(binding, targetPath, content, true) : QString();
    if (!operation.isEmpty() && m_db.commit())
        return operation;
    m_db.rollback();
    return {};
}

QString SyncStore::insertPrepared(const Binding &binding, const QString &targetPath,
                                  const QByteArray &content, bool provisional)
{
    const auto operation = uuid();
    QSqlQuery q(m_db);
    if (!m_ready || pathKey(targetPath) != pathKey(binding.path) || content.isEmpty() ||
        content.size() > Limits::kMaxFileBytes ||
        !statement(q,
                   "INSERT INTO uploads(scope,path,operation,target_path,content,digest,base,state,"
                   "provisional_binding) SELECT scope,path,?,?,?,?,?, 'prepared',? FROM bindings"
                   " WHERE scope=? AND path=? AND local_id=? AND remote_id=?",
                   {operation, QFileInfo(targetPath).absoluteFilePath(), content, digest(content),
                    sqlBytes(binding.etag), provisional, binding.scope, pathKey(binding.path),
                    binding.localId, binding.remoteId}) ||
        q.numRowsAffected() != 1)
        return {};
    return operation;
}

bool SyncStore::finish(const QString &operation, bool saved)
{
    if (!m_ready || !m_db.transaction())
        return false;
    QSqlQuery q(m_db);
    if (!saved)
    {
        bool ok = statement(q,
                            "SELECT scope,path,provisional_binding FROM uploads"
                            " WHERE operation=? AND state='prepared'",
                            {operation});
        const bool found = ok && q.next();
        const bool provisional = found && q.value(2).toBool();
        const auto scope = provisional ? q.value(0).toString() : QString();
        const auto path = provisional ? q.value(1).toString() : QString();
        q.finish();
        if (found)
            ok = statement(q, "DELETE FROM uploads WHERE operation=? AND state='prepared'",
                           {operation}) &&
                 q.numRowsAffected() == 1;
        if (ok && provisional)
            ok = statement(q,
                           "DELETE FROM bindings WHERE scope=? AND path=? AND revision=0"
                           " AND length(last_digest)=0 AND NOT EXISTS(SELECT 1 FROM uploads"
                           " WHERE scope=? AND path=?)",
                           {scope, path, scope, path});
        if (ok && m_db.commit())
            return true;
        m_db.rollback();
        return false;
    }
    const bool ok =
        statement(q,
                  "UPDATE bindings SET last_digest=(SELECT digest FROM uploads WHERE operation=?)"
                  " WHERE (scope,path)=(SELECT scope,path FROM uploads WHERE operation=?"
                  " AND state='prepared')",
                  {operation, operation}) &&
        q.numRowsAffected() == 1 &&
        statement(q,
                  "UPDATE uploads SET state='queued' WHERE operation=?"
                  " AND state='prepared'",
                  {operation}) &&
        q.numRowsAffected() == 1;
    if (ok && m_db.commit())
        return true;
    m_db.rollback();
    return false;
}

bool SyncStore::recover()
{
    QSqlQuery q(m_db);
    if (!m_ready || !q.exec("SELECT target_path,operation,digest,length(content) FROM uploads"
                            " WHERE state='prepared' ORDER BY seq"))
        return false;
    struct Prepared
    {
        QString path, operation;
        QByteArray digest;
        qint64 size;
    };
    QVector<Prepared> prepared;
    while (q.next())
        prepared.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toByteArray(),
                         q.value(3).toLongLong()});
    q.finish();
    for (const auto &item : prepared)
    {
        QFile file(item.path);
        bool saved = false;
        if (file.exists() && file.size() == item.size && item.size <= Limits::kMaxFileBytes)
        {
            if (!file.open(QIODevice::ReadOnly))
                continue;
            const auto bytes = file.read(item.size + 1);
            if (file.error() != QFile::NoError)
                continue;
            saved = digest(bytes) == item.digest;
        }
        if (!finish(item.operation, saved))
            return false;
    }
    return true;
}

bool SyncStore::removeMissingLegacyBindings()
{
    QSqlQuery q(m_db);
    if (!q.exec("SELECT scope,path FROM bindings b WHERE revision=0 AND length(last_digest)=0"
                " AND NOT EXISTS(SELECT 1 FROM uploads WHERE scope=b.scope AND path=b.path)"))
        return false;
    QList<QPair<QString, QString>> missing;
    while (q.next())
        if (!QFileInfo::exists(q.value(1).toString()))
            missing.append(qMakePair(q.value(0).toString(), q.value(1).toString()));
    q.finish();
    for (const auto &record : missing)
        if (!statement(q, "DELETE FROM bindings WHERE scope=? AND path=?",
                       {record.first, record.second}))
            return false;
    return true;
}

std::optional<SyncStore::Upload> SyncStore::claim(const QString &scope)
{
    QSqlQuery q(m_db);
    if (!m_ready ||
        !statement(q,
                   "SELECT u.seq,u.path,b.remote_id,u.operation,u.content,u.digest,"
                   "CASE u.state WHEN 'sending' THEN u.base ELSE b.etag END"
                   " FROM uploads u JOIN bindings b ON b.scope=u.scope AND b.path=u.path"
                   " WHERE u.scope=? AND u.state IN ('sending','queued')"
                   " AND b.conflict=0 AND b.blocked=0 AND NOT EXISTS("
                   " SELECT 1 FROM uploads earlier WHERE earlier.scope=u.scope"
                   " AND earlier.path=u.path AND earlier.seq<u.seq)"
                   " ORDER BY u.seq LIMIT 1",
                   {scope}) ||
        !q.next())
        return {};
    Upload next{q.value(0).toLongLong(),  scope,
                q.value(1).toString(),    q.value(2).toString(),
                q.value(3).toString(),    q.value(4).toByteArray(),
                q.value(5).toByteArray(), q.value(6).toByteArray()};
    q.finish();
    if (!statement(q, "UPDATE uploads SET state='sending',base=? WHERE seq=?",
                   {sqlBytes(next.base), next.sequence}) ||
        q.numRowsAffected() != 1)
        return {};
    return next;
}

bool SyncStore::acknowledge(const Upload &upload, const QByteArray &etag, qint64 revision)
{
    if (!m_ready || etag.isEmpty() || revision < 1 || !m_db.transaction())
        return false;
    QSqlQuery q(m_db);
    const bool ok = statement(q,
                              "DELETE FROM uploads WHERE seq=? AND operation=? AND scope=?"
                              " AND path=? AND state='sending'",
                              {upload.sequence, upload.operation, upload.scope, upload.path}) &&
                    q.numRowsAffected() == 1 &&
                    statement(q,
                              "UPDATE bindings SET etag=?,revision=? WHERE scope=? AND path=?"
                              " AND remote_id=?",
                              {etag, revision, upload.scope, upload.path, upload.remoteId}) &&
                    q.numRowsAffected() == 1;
    if (ok && m_db.commit())
        return true;
    m_db.rollback();
    return false;
}

bool SyncStore::pause(const Upload &upload, bool conflict, bool quotaFull)
{
    QSqlQuery q(m_db);
    return m_ready &&
           statement(q,
                     "UPDATE bindings SET conflict=?,blocked=? WHERE scope=?"
                     " AND path=? AND remote_id=?",
                     {conflict, conflict ? 0 : (quotaFull ? 2 : 1), upload.scope, upload.path,
                      upload.remoteId}) &&
           q.numRowsAffected() == 1;
}

bool SyncStore::recordRemoteChange(const QString &scope, const QString &remoteId, RemoteState state,
                                   const QByteArray &etag, qint64 revision)
{
    QSqlQuery q(m_db);
    return m_ready && statement(q,
                                "UPDATE bindings SET conflict=1,remote_state=?"
                                " WHERE scope=? AND remote_id=? AND revision<=? AND etag<>?",
                                {int(state), scope, remoteId, revision, etag});
}

bool SyncStore::retryBlocked(const QString &scope)
{
    QSqlQuery q(m_db);
    return m_ready && statement(q, "UPDATE bindings SET blocked=0 WHERE scope=?", {scope});
}
} // namespace lingya
