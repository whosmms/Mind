#pragma once
#include <QHash>
#include <QString>
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QToolButton;
class QWidget;

namespace lingya
{
namespace StyleChoices
{
class ColorBox;
}
// 属性页创建控件时绑定，后续刷新、提交与断开监听共享同一组类型化引用。
struct PropertyControls
{
    QFormLayout *form = nullptr;
    QComboBox *shape = nullptr;
    QToolButton *flowType = nullptr;
    QLineEdit *family = nullptr;
    QCheckBox *inherit = nullptr;
    QComboBox *size = nullptr;
    QCheckBox *bold = nullptr;
    QDoubleSpinBox *width = nullptr;
    QButtonGroup *group = nullptr;
    QPlainTextEdit *note = nullptr;
    QLineEdit *link = nullptr;
    QWidget *stylePanel = nullptr;
    QWidget *iconPanel = nullptr;
    QWidget *notePanel = nullptr;
    QLabel *styleError = nullptr;
    QLabel *iconError = nullptr;
    QLabel *noteError = nullptr;
    StyleChoices::ColorBox *fill = nullptr, *textColor = nullptr, *borderColor = nullptr;
    QHash<QString, QToolButton *> icons;
};
} // namespace lingya
