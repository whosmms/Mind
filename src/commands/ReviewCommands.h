#pragma once
#include "domain/Domain.h"
#include "features/ReviewSession.h"

#include <variant>

namespace lingya {

class CommandService;
class ProjectDocument;

// 复习卡片命令（X01；补 L-017：复习页的自评结果必须落库）。
// 卡片的内容编辑支持撤销。自评单独经 CommandService 校验并保存学习进度。
// 只读当前工程用于存在性/唯一性预检，不直接改数据。
class ReviewCommands {
public:
    ReviewCommands(CommandService* commands, const ProjectDocument* document);

    // 自评写回（规范§7.1）：Reviewed→status="review"、Mastered→status="mastered"，
    // 同时把lastReviewedAt置为当前UTC时间（卡片“最近复习”的唯一来源）。
    // 重试回到本轮队尾，复习间隔置为一天。三种自评均独立于内容撤销栈。
    std::variant<bool, AppError> gradeCard(const ID& cardId, ReviewMark mark);

    // 由节点新建卡片：正面=节点标题，背面=备注或直属子节点标题，status="new"、mode="linked"。
    // 节点缺失或无答案时返回NO_CONTENT；同一节点已有卡片返回CARD_EXISTS。
    std::variant<ID, AppError> addCard(const ID& sheetId, const ID& nodeId);

    struct Source
    {
        ID sheetId;
        ID nodeId;
    };

    // 依选择顺序返回新卡片ID。任一来源不合法时整批不写入，空选择不入历史。
    std::variant<QVector<ID>, AppError> addCards(const QVector<Source> &sources);

    // 删除卡片；不存在返回NOT_FOUND
    std::variant<bool, AppError> removeCard(const ID& cardId);

    // 源变化后的三种处置（规范§7.1）：
    // 按当前源重算正反面与哈希（保留id/status/最近复习时间）；
    // 保留自定义（mode改为custom，不再跟随源）；转为独立卡片（custom + missing）。
    std::variant<bool, AppError> refreshFromSource(const ID& cardId);
    std::variant<bool, AppError> keepCustom(const ID& cardId);
    std::variant<bool, AppError> makeStandalone(const ID& cardId);

private:
    CommandService* m_commands;
    const ProjectDocument* m_document;
};

}  // namespace lingya
