#pragma once

#include "remoteplay/PsnLogin.h"
#include "remoteplay/PsnTokenStore.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QtQmlIntegration>

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace mfplay::app
{

class SettingsController;

// The PSN accounts signed in on this PC and the browser sign-in that adds one:
// opens Sony's page in the default browser, takes the redirect URL pasted back
// and exchanges its code. Each account's tokens stay sealed in psn.json and are
// renewed before they expire; settings.json keeps the soonest expiry.
class PsnLoginClient : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by main()")

    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString failureTitle READ failureTitle NOTIFY stateChanged)
    Q_PROPERTY(QString failureMessage READ failureMessage NOTIFY stateChanged)
    Q_PROPERTY(QString accountId READ accountId NOTIFY stateChanged)
    Q_PROPERTY(QString expiryText READ expiryText NOTIFY stateChanged)
    Q_PROPERTY(QVariantList accounts READ accountList NOTIFY accountsChanged)

public:
    enum class State
    {
        Idle,
        Waiting,
        Exchanging,
        Succeeded,
        Failed,
    };
    Q_ENUM(State)

    enum class Failure
    {
        Unknown,
        Browser,
        MalformedRedirect,
        AccessDenied,
        Rejected,
        ExpiredCode,
        Network,
        Server,
        MalformedResponse,
        Storage,
    };

    PsnLoginClient(SettingsController& settings, std::optional<remoteplay::PsnTokenStore> store,
                   QObject* parent = nullptr);
    ~PsnLoginClient() override;

    [[nodiscard]] State state() const;
    [[nodiscard]] QString failureTitle() const;
    [[nodiscard]] QString failureMessage() const;
    // The Base64 account ID of the sign-in that just completed.
    [[nodiscard]] QString accountId() const;
    // When that sign-in's access token expires, in the dialog's format.
    [[nodiscard]] QString expiryText() const;
    // The signed-in accounts for the interface, newest first, each with its
    // `accountId` (Base64, empty until the PSN tells it), `name`, `signedIn`
    // (its access token is valid) and `detail`.
    [[nodiscard]] QVariantList accountList() const;

    // The signed-in accounts, newest first.
    [[nodiscard]] const std::vector<remoteplay::PsnAccount>& accounts() const;
    // The account's access token while it hasn't expired; empty otherwise.
    [[nodiscard]] std::string accessTokenFor(const remoteplay::AccountId& accountId) const;

    // Opens the authorize page in the default browser.
    Q_INVOKABLE void start();
    // Takes the URL the browser landed on and exchanges its code.
    Q_INVOKABLE void submitRedirect(const QString& text);
    Q_INVOKABLE void reset();
    // Forgets an account's sign-in on this PC, by its `accountId` as
    // `accounts` lists it.
    Q_INVOKABLE void forget(const QString& accountId);

signals:
    void stateChanged();
    // An account was added, renewed, identified or forgotten.
    void accountsChanged();

private:
    void exchangeCode(const std::string& code);
    void onSignInTokenReply(QNetworkReply* reply, std::uint64_t attempt);
    void onSignInUserReply(QNetworkReply* reply, std::uint64_t attempt);
    void succeed(remoteplay::PsnAccount account);
    void fail(Failure failure);
    void setState(State state);
    void abortPending();

    // Renews the due tokens shortly before they expire, so a reconnection
    // after a long session still finds a valid one.
    void scheduleRenewal();
    void renewDueTokens();
    void refreshAccount(const std::string& key);
    void onRefreshReply(QNetworkReply* reply, const std::string& key);
    // Asks the PSN who a version 1 sign-in belongs to.
    void identifyAccount(const std::string& key);
    void onIdentifyReply(QNetworkReply* reply, const std::string& key);
    [[nodiscard]] remoteplay::PsnAccount* findAccount(const std::string& key);

    QNetworkReply* postToken(const std::string& body);
    QNetworkReply* getUserInfo(const std::string& accessToken);
    void watchTimeout(QNetworkReply* reply);
    // Saves the accounts and tells the interface; false when they couldn't
    // be written.
    bool commitAccounts();

    static QString formatExpiry(remoteplay::Clock::time_point time);

    SettingsController& settings_;
    std::optional<remoteplay::PsnTokenStore> store_;
    std::vector<remoteplay::PsnAccount> accounts_;
    // The accounts whose renewal or identification is in flight, by key.
    std::set<std::string> busy_;
    // The tokens of the sign-in in progress, until the PSN says whose they are.
    remoteplay::PsnTokens signIn_;
    std::unique_ptr<QNetworkAccessManager> network_;
    QTimer renewal_;
    QPointer<QNetworkReply> pending_;
    QString accountId_;
    QString expiryText_;
    Failure failure_ = Failure::Unknown;
    State state_ = State::Idle;
    // Tells a reply of an abandoned sign-in from the current one.
    std::uint64_t attempt_ = 0;
};

} // namespace mfplay::app
