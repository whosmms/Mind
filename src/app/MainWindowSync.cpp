#include "app/MainWindow.h"

#include "document/ProjectDocument.h"
#include "services/FileService.h"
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
#include <QTemporaryFile>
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
        m_open = button(actions, QStringLiteral("下载并打开"), [this] { downloadCurrent(); });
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
        m_open->setText(versions ? QStringLiteral("下载历史副本") : QStringLiteral("下载并打开"));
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
    switch (m_sync->state(m_filePath, m_doc->project().id,
                          m_fileStamp ? m_fileStamp->sha256 : QByteArray()))
    {
        case SyncService::State::Local:
            return {};
        case SyncService::State::Pending:
            return QStringLiteral("云端待同步");
        case SyncService::State::Synced:
            return QStringLiteral("云端已同步");
        case SyncService::State::Conflict:
            return QStringLiteral("云端冲突");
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

void MainWindow::enableCloudSync()
{
    if (m_sync->origin().isEmpty())
        configureCloudSync();
    if (m_sync->origin().isEmpty())
        return;
    if (!m_sync->session())
        showOnlineAccount();
    if (!m_sync->session())
        return;
    const auto previous = m_sync->binding(m_filePath, m_doc->project().id);
    if (previous && previous->conflict)
    {
        if (QMessageBox::question(
                this, QStringLiteral("云端冲突"),
                QStringLiteral("云端已更新或删除。是否将当前内容另存为新的云端工程？"
                               "原工程和原队列会保留。")) != QMessageBox::Yes)
            return;
        const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("另存为新云端工程"), {},
                                                       QStringLiteral("灵芽思维工程 (*.lingya)"));
        const auto target = path.endsWith(".lingya", Qt::CaseInsensitive) ? path : path + ".lingya";
        if (!path.isEmpty() && (QFileInfo::exists(target) || QFileInfo(target).isSymLink()))
            QMessageBox::warning(this, QStringLiteral("另存工程"),
                                 QStringLiteral("请选择尚不存在的文件名。"));
        else if (!path.isEmpty())
            saveProjectTo(target);
        return;
    }
    if (!previous &&
        QMessageBox::question(this, QStringLiteral("启用云同步"),
                              QStringLiteral("将此工程已保存的完整内容发送到 %1 并保留云端历史？")
                                  .arg(m_sync->origin().toDisplayString())) != QMessageBox::Yes)
        return;
    if (!finishCanvasTitle(true) || !commitAllInlineNotes())
        return;
    if ((m_filePath.isEmpty() || m_doc->isModified()) && !saveProject(false))
        return;
    if (!m_fileStamp || !m_sync->enable(m_filePath, m_doc->project().id, m_fileStamp->sha256))
    {
        QMessageBox::warning(
            this, QStringLiteral("云同步"),
            QStringLiteral("无法登记同步任务。请检查本机同步记录及工程文件是否在外部改动。"));
        return;
    }
    m_syncSaveError.clear();
    m_sync->retry();
    updateStatusLine();
}

void MainWindow::showCloudProjects()
{
    if (m_sync->origin().isEmpty() || m_sync->paused())
        configureCloudSync();
    if (m_sync->origin().isEmpty() || m_sync->paused())
        return;
    if (!m_sync->session())
        showOnlineAccount();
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
            const auto savedName =
                QFileDialog::getSaveFileName(this, QStringLiteral("保存云端工程副本"), {},
                                             QStringLiteral("灵芽思维工程 (*.lingya)"));
            if (savedName.isEmpty())
                return QStringLiteral("已取消下载。");
            const auto path = savedName.endsWith(".lingya", Qt::CaseInsensitive)
                                  ? savedName
                                  : savedName + ".lingya";
            const QFileInfo target(path);
            if (target.exists() || target.isSymLink() || target.isJunction())
                return QStringLiteral("请选择尚不存在的目标，避免覆盖本地工程。");
            if (!m_sessionUser.isEmpty() &&
                UserFileService::classify(activeSessionRoot(), m_sessionUser, path) ==
                    UserFileService::Access::Others)
                return QStringLiteral("不能写入其他用户的文件区。");
            QTemporaryFile temporary(target.dir().filePath(".lingya-cloud-XXXXXX"));
            if (!temporary.open() || temporary.write(reply.content) != reply.content.size() ||
                !temporary.flush())
                return QStringLiteral("不能写入临时下载文件。");
            temporary.close();
            const auto checked = FileService::load(temporary.fileName());
            const auto *project = std::get_if<Project>(&checked);
            if (!project)
                return QStringLiteral("下载工程未通过严格文件校验。");
            if (!confirmDiscard())
                return QStringLiteral("当前工程保持打开，已取消切换。");
            if (session != m_sync->session() || origin != m_sync->origin())
                return QStringLiteral("账号或服务已切换，请重新下载。");
            if (!temporary.rename(target.absoluteFilePath()))
                return QStringLiteral("不能创建本机副本，请选择其他文件名。");
            temporary.setAutoRemove(false);
            const bool opened = openFile(target.absoluteFilePath());
            if (!opened)
                return QStringLiteral("文件已保存，请在本机手动打开。");
            if (current &&
                QMessageBox::question(
                    this, QStringLiteral("继续云同步"),
                    QStringLiteral("将这个本机文件绑定到下载的云端工程，今后正式保存时同步？")) ==
                    QMessageBox::Yes)
            {
                if (origin != m_sync->origin() ||
                    !m_sync->attachDownload(*session, target.absoluteFilePath(), project->id,
                                            remoteId, reply))
                    QMessageBox::information(
                        this, QStringLiteral("云同步"),
                        QStringLiteral("已打开独立副本。此云端工程可能已绑定到另一份本机文件。"));
                updateStatusLine();
            }
            return {};
        },
        this);
    browser.exec();
}
} // namespace lingya
