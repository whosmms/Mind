#include "document/ProjectDocument.h"
#include "ai/AiMaterial.h"
#include "domain/Limits.h"
#include "services/ProjectJson.h"
#include <QCryptographicHash>

#include <algorithm>
#include <variant>

namespace lingya {


ProjectDocument::ProjectDocument(QObject* parent) : QObject(parent) {}

const Project& ProjectDocument::project() const {
    return m_project;
}

Project ProjectDocument::snapshot() const {
    return m_project;
}

qint64 ProjectDocument::sessionRevision() const {
    return m_sessionRevision;
}

bool ProjectDocument::isModified() const {
    return m_dirty;
}

void ProjectDocument::replaceProject(Project next) {
    // 打开新工程建立新会话；撤销历史由CommandService::clearHistory清空（§5.1）
    if (!next.drafts.isEmpty())
    {
        Project withSnapshots = next;
        if (AiMaterial::restoreLegacyDraftSources(withSnapshots) &&
            ProjectJson::toBytes(withSnapshots).size() <= Limits::kMaxFileBytes)
            next = std::move(withSnapshots);
    }
    m_studyProgress.clear();
    m_savedDigest.clear();
    applySnapshot(std::move(next));
}

void ProjectDocument::applySnapshot(Project next) {
    // 只变更数据，不在此处发信号：QUndoStack::push/undo/redo的重放栈内canUndo尚未就绪，
    // changed由CommandService在栈操作完成后经notifyChanged()统一发出（见D-M0-13）
    if (!m_studyProgress.isEmpty())
        for (auto &card : next.cards)
        {
            const auto progress = m_studyProgress.constFind(card.id);
            if (progress != m_studyProgress.cend())
            {
                card.status = progress->status;
                card.lastReviewedAt = progress->reviewedAt;
                card.reviewIntervalDays = progress->intervalDays;
            }
        }
    m_project = std::move(next);
    ++m_sessionRevision;   // 编辑、撤销、重做、替换工程都递增，拒绝迟到结果的依据（§5.1）
    m_dirty = true;
}

void ProjectDocument::notifyChanged() {
    // 统一的变更通知出口：调用时机=栈/保存操作完成后，保证槽内canUndo/canRedo已就绪（D-M0-13）
    emit changed(m_sessionRevision);
}

void ProjectDocument::setClean() {
    m_savedDigest =
        QCryptographicHash::hash(ProjectJson::toBytes(m_project), QCryptographicHash::Sha256);
    m_dirty = false;
}

void ProjectDocument::checkSavedState()
{
    // 用回放后的实际内容比较，避免遗漏独立于撤销栈的复习进度和工作表位置。
    m_dirty = m_savedDigest.isEmpty() ||
              m_savedDigest != QCryptographicHash::hash(ProjectJson::toBytes(m_project),
                                                        QCryptographicHash::Sha256);
}

bool ProjectDocument::setActiveSheet(const ID& sheetId) {
    // 视图定位不是内容编辑：不经SnapshotCommand，所以不压撤销记录、不递增sessionRevision（D-M1-08）。
    // activeSheetId随工程存盘，改了就确实与磁盘上的版本不同，因此置脏。
    if (sheetId.isEmpty()) return false;
    const bool exists = std::any_of(m_project.sheets.cbegin(), m_project.sheets.cend(),
                                    [&sheetId](const Sheet& sheet) {
                                        return std::visit([](const auto& s) { return s.id; }, sheet) ==
                                               sheetId;
                                    });
    if (!exists) return false;
    if (m_project.activeSheetId == sheetId) return true;
    m_project.activeSheetId = sheetId;
    m_dirty = true;
    notifyChanged();
    return true;
}

}  // namespace lingya
