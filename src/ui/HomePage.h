#pragma once
#include <QColor>
#include <QIcon>
#include <QVector>
#include <QWidget>
#include <functional>
class QGridLayout;
class QListWidget;
class QLabel;
class QLineEdit;
class QPushButton;
class QResizeEvent;
class QVBoxLayout;

namespace lingya
{
// 首页只呈现本机最近工程和模板意图；文件保护、账号权限与加载仍由宿主处理。
class HomePage final : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor previewAccent READ previewAccent WRITE setPreviewAccent)
  public:
    explicit HomePage(QWidget *parent = nullptr);
    void setRecentFiles(const QVector<QString> &paths, const QStringList &pinned,
                        const std::function<QIcon(const QString &)> &thumbnail);
    void setCurrentTitle(const QString &title, const QIcon &preview = {});
  signals:
    void templateRequested(QString kind);
    void templateGalleryRequested();
    void openRequested();
    void importRequested();
    void cloudRequested();
    void recentRequested(QString path);
    void removeRecentRequested(QString path);
    void recentPinRequested(QString path, bool pinned);
    void continueRequested();
    void preferencesRequested();

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    QColor previewAccent() const
    {
        return m_previewAccent;
    }
    void setPreviewAccent(const QColor &accent);
    void arrangeCards();
    void filterRecents();
    void sizeRecentRows();
    QWidget *m_navigation = nullptr;
    QGridLayout *m_cardLayout = nullptr;
    QVector<QPushButton *> m_cards;
    QColor m_previewAccent{QStringLiteral("#247A62")};
    QListWidget *m_recents = nullptr;
    QVBoxLayout *m_sections = nullptr;
    QWidget *m_recentSection = nullptr;
    QLineEdit *m_recentSearch = nullptr;
    QLabel *m_empty = nullptr;
    QLabel *m_current = nullptr;
    QLabel *m_cover = nullptr;
    qsizetype m_recentGeneration = 0;
    int m_columns = 0;
};
} // namespace lingya
