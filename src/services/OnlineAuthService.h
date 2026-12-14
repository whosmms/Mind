#pragma once
#include "ai/SecretStore.h"
#include <QJsonObject>
#include <QDeadlineTimer>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <optional>

namespace lingya
{
// IF-A-20261107-009：仅处理身份，完全不读取或上传工程。
class OnlineAuthService : public QObject
{
    Q_OBJECT
  public:
    struct Config
    {
        QString projectUrl;
        QString publishableKey;
    };
    explicit OnlineAuthService(const QString &profileRoot, QObject *parent = nullptr,
                               QNetworkAccessManager *transport = nullptr,
                               std::unique_ptr<SecretStore> store = {}, int timeoutMs = 20000);
    ~OnlineAuthService() override;
    static bool validConfig(const Config &config);
    static bool validEmail(const QString &email);
    static bool validPassword(const QString &password);
    Config config() const
    {
        return m_config;
    }
    bool configure(const Config &config, bool save = true);
    void loadConfiguration(const QString &bundledFile = {});
    bool usesBundledProject() const
    {
        return !m_bundledProject.isEmpty() && m_config.projectUrl == m_bundledProject;
    }
    bool configured() const
    {
        return validConfig(m_config);
    }
    bool busy() const
    {
        return !m_reply.isNull();
    }
    bool loggedIn() const
    {
        return !m_userId.isEmpty();
    }
    QString email() const
    {
        return m_email;
    }
    QString localUserId() const;
    QString localFilesRoot() const;
    struct SyncAccess
    {
        QString issuer, user;
        QByteArray bearer;
        quint64 session;
    };
    std::optional<SyncAccess> syncAccess() const;
    bool refreshForSync();
    void login(const QString &email, const QString &password, bool remember);
    void signUp(const QString &email, const QString &password);
    void confirmSignUp(const QString &email, const QString &code, bool remember);
    void resendConfirmation(const QString &email);
    void requestReset(const QString &email);
    void resetPassword(const QString &email, const QString &code, const QString &password);
    void restore();
    void logout();
    void cancel();
  signals:
    void configurationChanged();
    void signedIn();
    void signedOut();
    void busyChanged(bool busy);
    void completed(const QString &message);
    void failed(const QString &message);

  private:
    using Completion = std::function<void(const QJsonObject &, int)>;
    void request(const QString &path, const QJsonObject &body, Completion done,
                 const QString &bearer = {}, bool put = false);
    bool checkInput(const QString &email, const QString &password = {}, bool checkPassword = false);
    bool acceptSession(const QJsonObject &data, bool remember, const QString &expectedEmail = {},
                       bool renewing = false);
    void clearSession(bool forget);
    void scheduleRefreshRetry();
    QString m_root;
    QString m_bundledProject;
    Config m_config;
    QNetworkAccessManager *m_network;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<SecretStore> m_store;
    bool m_injectedStore = false;
    bool m_remember = false;
    QString m_access, m_refresh, m_userId, m_email;
    QDeadlineTimer m_accessExpiry;
    quint64 m_session = 0;
    QTimer m_refreshTimer;
    bool m_refreshPending = false;
    int m_refreshBackoff = 1000;
    int m_timeoutMs;
};
} // namespace lingya
