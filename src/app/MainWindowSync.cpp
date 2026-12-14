#include "app/MainWindow.h"
#include "commands/CommandService.h"

#include "document/ProjectDocument.h"
#include "services/FileService.h"
#include "services/SettingsService.h"
#include "services/RecoveryService.h"
#include "services/SyncService.h"
#include "services/UserFileService.h"

#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <utility>

namespace lingya
{
namespace
{
QString canonicalUuid(const QString &text)
{
    const QUuid id(text);
    return id.isNull() ? QString() : id.toString(QUuid::WithoutBraces);
}

class CloudBrowser : public QDialog
{
    enum class Change
    {
        Restore,
        Delete,
        Purge
    };

  public:
    using Download = std::function<QString(const QString &, bool, const SyncService::Response &)>;

    CloudBrowser(SyncService *sync, quint64 session, Download download, QWidget *parent)
        : QDialog(parent), m_sync(sync), m_session(session), m_download(std::move(download))
    {
        setObjectName("cloudProjects");
        setWindowTitle(QStringLiteral("云端工程"));
        resize(680, 480);
        auto *column = new QVBoxLayout(this);
        m_message = new QLabel(this);
        m_message->setTextFormat(Qt::PlainText);
        m_message->setWordWrap(true);
        column->addWidget(m_message);
        m_rows = new QListWidget(this);
        m_rows->setObjectName("cloudProjectList");
        m_rows->setAlternatingRowColors(true);
        column->addWidget(m_rows, 1);
        auto *pages = new QHBoxLayout;
        m_back = button(pages, QStringLiteral("返回工程列表"), [this] { projects(); });
        m_previous =
            button(pages, QStringLiteral("上一页"), [this] { fetch(qMax(0, m_offset - 50)); });
        m_next = button(pages, QStringLiteral("下一页"), [this] { fetch(m_nextOffset); });
        m_refresh = button(pages, QStringLiteral("刷新"), [this] { fetch(m_offset, true); });
        m_refresh->setObjectName("cloudRefresh");
        column->addLayout(pages);
        auto *actions = new QHBoxLayout;
        m_open = button(actions, QStringLiteral("打开工程"), [this] { downloadCurrent(); });
        m_open->setObjectName("cloudOpen");
        m_history = button(actions, QStringLiteral("云端历史"), [this] { history(); });
        m_history->setObjectName("cloudHistory");
        m_restore =
            button(actions, QStringLiteral("恢复所选版本"), [this] { mutate(Change::Restore); });
        m_restore->setObjectName("cloudRestore");
        m_delete =
            button(actions, QStringLiteral("移至云端回收"), [this] { mutate(Change::Delete); });
        m_purge =
            button(actions, QStringLiteral("永久清空云端版本"), [this] { mutate(Change::Purge); });
        actions->addStretch();
        button(actions, QStringLiteral("关闭"), [this] { reject(); });
        column->addLayout(actions);
        connect(m_rows, &QListWidget::currentRowChanged, this, [this] { updateButtons(); });
        connect(m_rows, &QListWidget::itemActivated, this,
                [this]
                {
                    if (m_open->isEnabled())
                        downloadCurrent();
                });
        connect(m_sync, &SyncService::stateChanged, this, [this] { updateButtons(); });
        projects();
    }

  private:
    void projects()
    {
        m_project.clear();
        m_projectEtag.clear();
        fetch(0);
    }

    QPushButton *button(QHBoxLayout *row, const QString &label, const std::function<void()> &call)
    {
        auto *control = new QPushButton(label, this);
        control->setAutoDefault(false);
        connect(control, &QPushButton::clicked, this, call);
        row->addWidget(control);
        return control;
    }

    QJsonObject selection() const
    {
        const auto *item = m_rows->currentItem();
        return item ? item->data(Qt::UserRole).toJsonObject() : QJsonObject{};
    }

    void updateButtons()
    {
        const bool active = m_sync->session() == m_session && !m_sync->paused() && !m_busy;
        m_rows->setEnabled(active);
        const auto selected = selection();
        const bool versions = !m_project.isEmpty();
        const bool available = active && !selected.isEmpty();
        const bool deleted = selected.value("deleted_at").isString();
        const bool purged = selected.value("purged_at").isString();
        const bool live = available && !deleted;
        m_open->setText(versions ? QStringLiteral("打开历史副本") : QStringLiteral("打开工程"));
        m_open->setEnabled(available && (versions || live));
        m_back->setVisible(versions);
        m_back->setEnabled(active);
        m_history->setVisible(!versions);
        m_history->setEnabled(available && !purged);
        m_restore->setVisible(versions);
        m_restore->setEnabled(available);
        m_delete->setVisible(!versions);
        m_delete->setEnabled(live);
        m_purge->setVisible(!versions && deleted && !purged);
        m_purge->setEnabled(available && deleted && !purged);
        m_previous->setEnabled(active && m_offset > 0);
        m_refresh->setEnabled(active);
        m_next->setEnabled(active && m_nextOffset >= 0);
        if (m_sync->session() != m_session)
            m_message->setText(QStringLiteral("账号已切换，请关闭后重新打开云端工程。"));
    }

    void send(const QByteArray &method, const QString &route, const SyncService::Headers &headers,
              const QByteArray &body, SyncService::Reply done)
    {
        if (m_busy || m_sync->session() != m_session)
            return;
        m_busy = true;
        m_message->setText(QStringLiteral("正在访问云端…"));
        updateButtons();
        const QPointer<CloudBrowser> guard(this);
        m_sync->request(m_session, method, route, headers, body,
                        [guard, done = std::move(done)](SyncService::Response response)
                        {
                            if (!guard)
                                return;
                            guard->m_busy = false;
                            if (!response.ok())
                                guard->m_message->setText(response.error);
                            else
                                done(std::move(response));
                            if (guard)
                                guard->updateButtons();
                        });
    }

    void fetch(int offset, bool refresh = false)
    {
        if (m_busy)
            return;
        const auto path = m_project.isEmpty()
                              ? QStringLiteral("/v1/projects")
                              : QStringLiteral("/v1/projects/%1/versions").arg(m_project);
        const auto key = m_project.isEmpty() ? QStringLiteral("id") : QStringLiteral("revision");
        const auto previous = selection().value(key);
        if (!refresh)
        {
            m_rows->clear();
            m_nextOffset = -1;
        }
        m_offset = offset;
        send("GET", path + QStringLiteral("?limit=50&offset=%1").arg(offset), {}, {},
             [this, key, previous, refresh](const SyncService::Response &response)
             {
                 const auto page = QJsonDocument::fromJson(response.content).object();
                 if (!page.value("items").isArray())
                 {
                     m_message->setText(QStringLiteral("云端列表格式无效。"));
                     return;
                 }
                 m_rows->clear();
                 int selectedRow = -1;
                 for (const auto &value : page.value("items").toArray())
                 {
                     const auto item = value.toObject();
                     const auto title = item.value("title").toString();
                     const bool versions = !m_project.isEmpty();
                     const auto revision =
                         item.value(versions ? "revision" : "head_revision").toInteger();
                     if (revision < 1 ||
                         (!versions && canonicalUuid(item.value("id").toString()).isEmpty()))
                         continue;
                     const auto date =
                         item.value(versions ? "created_at" : "updated_at").toString();
                     QString storage;
                     if (!versions && item.value("purged_at").isString())
                         storage = QStringLiteral(" · 云端版本已清空");
                     else if (!versions && item.value("deleted_at").isString())
                         storage = QStringLiteral(" · 回收站占用 %1")
                                       .arg(QLocale().formattedDataSize(
                                           item.value("stored_bytes").toInteger()));
                     auto *row =
                         new QListWidgetItem(QStringLiteral("%1 · 第 %2 版 · %3%4")
                                                 .arg(title)
                                                 .arg(revision)
                                                 .arg(date.left(19).replace('T', ' '), storage),
                                             m_rows);
                     row->setData(Qt::UserRole, item);
                     if (refresh && item.value(key) == previous)
                         selectedRow = m_rows->row(row);
                 }
                 m_nextOffset = page.value("next_offset").toInt(-1);
                 m_message->setText(m_rows->count()
                                        ? QStringLiteral("第 %1 页").arg(m_offset / 50 + 1)
                                        : QStringLiteral("没有可显示的工程或版本。"));
                 if (m_rows->count())
                 {
                     m_rows->setCurrentRow(refresh ? selectedRow : 0);
                     if (refresh && selectedRow < 0)
                         m_message->setText(QStringLiteral("列表已刷新，请重新选择工程或版本。"));
                 }
             });
    }

    void history()
    {
        const auto project = selection();
        m_project = canonicalUuid(project.value("id").toString());
        m_projectEtag = project.value("etag").toString().toLatin1();
        fetch(0);
    }

    void downloadCurrent()
    {
        const auto selected = selection();
        const bool version = !m_project.isEmpty();
        const auto id = version ? m_project : canonicalUuid(selected.value("id").toString());
        const auto revision = selected.value("revision").toInteger();
        auto route = QStringLiteral("/v1/projects/") + id;
        if (version)
            route += QStringLiteral("/versions/") + QString::number(revision);
        send("GET", route, {}, {},
             [this, id, version](const SyncService::Response &reply)
             {
                 const auto error = m_download(id, !version, reply);
                 if (error.isEmpty())
                     accept();
                 else
                     m_message->setText(error);
             });
    }

    void mutate(Change change)
    {
        const bool restore = change == Change::Restore;
        const auto selected = selection();
        const auto id = restore ? m_project : canonicalUuid(selected.value("id").toString());
        const auto base = restore ? m_projectEtag : selected.value("etag").toString().toLatin1();
        if (id.isEmpty() || base.isEmpty())
            return;
        QString text;
        switch (change)
        {
            case Change::Restore:
                text = QStringLiteral("将第 %1 版恢复为新的云端版本？本机文件不会被覆盖。")
                           .arg(selected.value("revision").toInteger());
                break;
            case Change::Delete:
                text = QStringLiteral("将此工程移到云端回收站？回收站版本仍计入账号容量。");
                break;
            case Change::Purge:
                text = QStringLiteral("永久清空这个工程的全部云端版本以释放配额？"
                                      "此操作不可撤销，本机文件会保留。");
                break;
        }
        if (QMessageBox::question(this, windowTitle(), text, QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes)
            return;
        auto route = QStringLiteral("/v1/projects/") + id;
        QByteArray body;
        if (restore)
        {
            route += "/restore";
            body = QJsonDocument(QJsonObject{{"revision", selected.value("revision")}})
                       .toJson(QJsonDocument::Compact);
        }
        else if (change == Change::Purge)
            route += "/trash";
        const auto operation = QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1();
        send(restore ? "POST" : "DELETE", route,
             {{"If-Match", base},
              {"Idempotency-Key", operation},
              {"Content-Type", "application/json"}},
             body, [this](const auto &) { projects(); });
    }

    SyncService *m_sync;
    quint64 m_session;
    Download m_download;
    QLabel *m_message;
    QListWidget *m_rows;
    QPushButton *m_back, *m_previous, *m_next, *m_refresh, *m_open, *m_history, *m_restore,
        *m_delete, *m_purge;
    QString m_project;
    QByteArray m_projectEtag;
    int m_offset = 0, m_nextOffset = -1;
    bool m_busy = false;
};
} // namespace

bool MainWindow::syncSaveTargetAllowed(const QString &path)
{
    if (!m_sync || SyncStore::pathKey(path) == SyncStore::pathKey(m_filePath) ||
        !m_sync->binding(path, {}))
        return true;
    QMessageBox::warning(
        this, QStringLiteral("另存工程"),
        QStringLiteral("这个路径已绑定云端工程。请选择新文件名，或打开该工程后原位保存。"));
    return false;
}

QString MainWindow::cloudStatus()
{
    if (!m_syncSaveError.isEmpty())
        return QStringLiteral("需要补同步（%1）").arg(m_syncSaveError);
    if (!m_sync)
        return {};
    if (!m_cloudOwner.isEmpty() && m_cloudOwner != m_sync->cloudSpace())
        return QStringLiteral("请登录工程所属账号");
    const auto state = m_cloudRef.key.isEmpty()
                           ? m_sync->state(m_filePath, m_doc->project().id,
                                           m_fileStamp ? m_fileStamp->sha256 : QByteArray())
                           : m_sync->state(m_cloudRef.key, m_doc->project().id, m_cloudRef.digest);
    switch (state)
    {
        case SyncService::State::Local:
            return {};
        case SyncService::State::Pending:
            return QStringLiteral("等待云端确认");
        case SyncService::State::Synced:
            return m_doc->isModified() ? QStringLiteral("等待保存修改")
                                       : QStringLiteral("已保存到云端");
        case SyncService::State::Conflict:
            return QStringLiteral("云端冲突 · 请另存为云端副本");
        case SyncService::State::CloudChanged:
            return QStringLiteral("云端版本已变化");
        case SyncService::State::CloudDeleted:
            return QStringLiteral("云端已删除");
        case SyncService::State::Paused:
            return QStringLiteral("云同步已暂停");
        case SyncService::State::LoginRequired:
            return QStringLiteral("云同步需重新登录");
        case SyncService::State::NeedsSync:
            return QStringLiteral("需要补同步");
        case SyncService::State::QuotaFull:
            return QStringLiteral("云端配额已满 · 可永久清空回收站工程后补同步");
    }
    return {};
}

void MainWindow::configureCloudSync()
{
    bool accepted = false;
    const auto address = QInputDialog::getText(
        this, QStringLiteral("云同步服务设置"),
        m_sync->paused() ? QStringLiteral("云同步已暂停。确认 HTTPS 源站即可恢复发送。")
                         : QStringLiteral("HTTPS 同步源站（留空暂停发送）"),
        QLineEdit::Normal,
        (m_sync->origin().isEmpty() ? SyncService::suggestedOrigin() : m_sync->origin()).toString(),
        &accepted);
    if (accepted && !m_sync->configure(address))
        QMessageBox::warning(this, QStringLiteral("云同步服务设置"),
                             QStringLiteral("请输入 HTTPS 源站地址，并检查本机配置目录是否可写。"));
}

QVector<QString> MainWindow::visibleRecentFiles() const
{
    auto files = SettingsService::recentFiles();
    const auto online = QDir(m_sessionRoot).absoluteFilePath("online") + "/";
    files.removeIf(
        [&](const QString &path)
        {
            const auto absolute = QFileInfo(path).absoluteFilePath();
            return absolute.startsWith(online, Qt::CaseInsensitive) ||
                   UserFileService::classify(m_sessionRoot, {}, absolute) !=
                       UserFileService::Access::Public;
        });
    return files;
}

void MainWindow::resetCloudProject()
{
    if (m_cloudTimer)
        m_cloudTimer->stop();
    m_cloudRef = {};
    m_cloudOwner.clear();
    m_syncSaveError.clear();
    m_startupBlank = false;
}

void MainWindow::beginCloudProject()
{
    if (!m_onlineSession)
        return;
    if (m_sync->cloudSpace().isEmpty())
    {
        statusBar()->showMessage(QStringLiteral("请检查云同步服务设置，当前工程尚未保存。"), 10000);
        return;
    }
    m_cloudOwner = m_sync->cloudSpace();
    saveCloudProject();
}

bool MainWindow::saveCloudProject(bool copy)
{
    if (copy && !m_onlineSession)
        showOnlineAccount();
    const auto space = m_sync->cloudSpace();
    if (!m_onlineSession || space.isEmpty() || (!m_cloudOwner.isEmpty() && space != m_cloudOwner))
    {
        statusBar()->showMessage(QStringLiteral("请登录原账号并检查云同步服务，或导出本地副本。"),
                                 10000);
        return false;
    }
    const auto result =
        m_sync->saveCloud(m_doc->project(), copy ? SyncService::CloudRef{} : m_cloudRef);
    if (const auto *error = std::get_if<AppError>(&result))
    {
        m_syncSaveError = error->message;
        updateStatusLine();
        statusBar()->showMessage(error->message, 10000);
        return false;
    }
    m_cloudTimer->stop();
    m_cloudRef = std::get<SyncService::CloudRef>(result);
    m_cloudOwner = space;
    m_startupBlank = false;
    m_filePath.clear();
    m_fileStamp.reset();
    m_historyCopy = false;
    m_syncSaveError.clear();
    // 队列已持久化后再移动保存点。状态栏仍等服务器确认才显示已保存。
    m_doc->setClean();
    if (m_lastBackupAt)
        RecoveryService::clear(m_recoveryRoot, m_doc->project().id);
    m_lastBackupAt.reset();
    setWindowTitle(m_doc->project().title + QStringLiteral(" - 灵芽思维"));
    updateStatusLine();
    if (m_homeVisible)
        refreshHomePage();
    return true;
}

void MainWindow::renameProject()
{
    if (!finishCanvasTitle(true) || !commitAllInlineNotes())
        return;
    bool ok = false;
    const auto name =
        QInputDialog::getText(this, QStringLiteral("重命名工程"), QStringLiteral("工程名称"),
                              QLineEdit::Normal, m_doc->project().title, &ok)
            .trimmed();
    if (!ok || name.isEmpty() || name == m_doc->project().title)
        return;
    const auto result = m_commands->applyEdit(QStringLiteral("重命名工程"),
                                              [name](Project &project) { project.title = name; });
    if (const auto *error = std::get_if<AppError>(&result))
        statusBar()->showMessage(error->message, 8000);
}

void MainWindow::enableCloudSync()
{
    if (!m_onlineSession)
        showOnlineAccount();
    if (!m_onlineSession)
        return;
    if (m_sync->origin().isEmpty() || m_sync->paused())
        configureCloudSync();
    if (!m_sync->session() || m_sync->paused())
        return;
    m_sync->retry();
    updateStatusLine();
}

void MainWindow::showPendingProjects()
{
    if (!m_onlineSession)
        showOnlineAccount();
    const auto session = m_sync->session();
    if (!session)
        return;
    const auto space = m_sync->cloudSpace();
    QStringList labels;
    QStringList keys;
    for (const auto &key : m_sync->pendingCloudKeys())
    {
        const auto decoded = FileService::decode(m_sync->pendingContent(key));
        if (const auto *project = std::get_if<Project>(&decoded))
        {
            labels << QStringLiteral("%1. %2").arg(labels.size() + 1).arg(project->title);
            keys << key;
        }
    }
    if (keys.isEmpty())
    {
        statusBar()->showMessage(QStringLiteral("当前账号暂无可打开的待上传工程。"), 6000);
        return;
    }
    bool accepted = false;
    const auto label = QInputDialog::getItem(this, QStringLiteral("待上传工程"),
                                             QStringLiteral("选择尚未收到云端确认的工程"), labels,
                                             0, false, &accepted);
    const int index = labels.indexOf(label);
    if (!accepted || index < 0 || !confirmDiscard() || session != m_sync->session() ||
        space != m_sync->cloudSpace())
        return;
    const auto bytes = m_sync->pendingContent(keys.at(index));
    auto decoded = FileService::decode(bytes);
    auto *project = std::get_if<Project>(&decoded);
    if (!project)
    {
        statusBar()->showMessage(QStringLiteral("待传内容已变化，请重新打开云端工程。"), 8000);
        return;
    }
    m_filePath.clear();
    m_fileStamp.reset();
    loadNewDocument(std::move(*project));
    m_cloudOwner = space;
    m_cloudRef = {keys.at(index), SyncStore::digest(bytes)};
    updateStatusLine();
}

void MainWindow::showCloudProjects()
{
    if (!m_onlineSession)
        showOnlineAccount();
    if (!m_onlineSession)
        return;
    if (m_sync->origin().isEmpty() || m_sync->paused())
        configureCloudSync();
    if (m_sync->origin().isEmpty() || m_sync->paused())
        return;
    const auto session = m_sync->session();
    if (!session)
        return;
    const auto origin = m_sync->origin();
    CloudBrowser browser(
        m_sync, *session,
        [this, session, origin](const QString &remoteId, bool current,
                                const SyncService::Response &reply) -> QString
        {
            if (reply.digest != SyncStore::digest(reply.content) || reply.revision < 1 ||
                reply.etag.isEmpty())
                return QStringLiteral("云端文件校验失败。");
            auto decoded = FileService::decode(reply.content);
            auto *project = std::get_if<Project>(&decoded);
            if (!project)
                return QStringLiteral("云端工程未通过严格校验，已保留当前工程。");
            if (!confirmDiscard())
                return QStringLiteral("已取消切换。");
            if (session != m_sync->session() || origin != m_sync->origin())
                return QStringLiteral("账号或服务已切换，请重新打开。");
            std::optional<SyncService::CloudRef> ref;
            if (current)
            {
                ref = m_sync->openCloud(*session, project->id, remoteId, reply);
                if (!ref)
                    return QStringLiteral(
                        "无法安全打开。请先检查待上传工程、其他窗口或旧版绑定，再刷新列表。");
            }
            m_filePath.clear();
            m_fileStamp.reset();
            loadNewDocument(std::move(*project), !current);
            m_historyCopy = !current;
            if (current)
                m_cloudOwner = m_sync->cloudSpace();
            if (ref)
                m_cloudRef = *ref;
            updateStatusLine();
            return {};
        },
        this);
    browser.exec();
}
} // namespace lingya
