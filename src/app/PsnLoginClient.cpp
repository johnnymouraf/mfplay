#include "app/PsnLoginClient.h"

#include "app/SettingsController.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <chrono>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include <spdlog/spdlog.h>

namespace mfplay::app
{

namespace
{

using namespace Qt::StringLiterals;
using remoteplay::Clock;
using remoteplay::PsnAccount;

constexpr int kRequestTimeoutMs = 15000;
constexpr int kServerErrorStatus = 500;
constexpr int kOkStatus = 200;
constexpr int kBadRequestStatus = 400;
// The access token is renewed this long before it expires.
constexpr auto kRenewalMargin = std::chrono::minutes(5);
// A renewal the network or the PSN turned down is tried again after a minute.
constexpr int kRenewalRetryMs = 60000;

struct FailureText
{
    QString title;
    QString message;
};

FailureText failureText(PsnLoginClient::Failure failure)
{
    switch (failure)
    {
    case PsnLoginClient::Failure::ExpiredCode:
        return {u"O código expirou ou já foi usado."_s,
                u"Ele vale por poucos minutos depois do login. Entre com a PSN de novo para "
                u"gerar outro."_s};
    case PsnLoginClient::Failure::AccessDenied:
        return {u"Login cancelado na PSN"_s,
                u"Você não autorizou o acesso. Entre com a PSN de novo quando quiser."_s};
    case PsnLoginClient::Failure::MalformedRedirect:
        return {u"O link de retorno não tem o código"_s,
                u"Copie o endereço completo da página para onde a PSN redirecionou o navegador "
                u"e cole aqui."_s};
    case PsnLoginClient::Failure::Rejected:
        return {u"A PSN recusou o acesso"_s, u"Entre com a PSN de novo."_s};
    case PsnLoginClient::Failure::Network:
        return {u"Não foi possível falar com a PSN"_s,
                u"Confira a conexão com a internet e tente de novo."_s};
    case PsnLoginClient::Failure::Server:
        return {u"A PSN não respondeu"_s, u"Tente de novo em instantes."_s};
    case PsnLoginClient::Failure::MalformedResponse:
        return {u"Resposta inesperada da PSN"_s, u"Tente de novo. Se continuar, veja o log."_s};
    case PsnLoginClient::Failure::Storage:
        return {u"Não foi possível salvar o login"_s,
                u"Os tokens não foram gravados no disco. Veja o log em "
                u"%LOCALAPPDATA%\\MFPlay\\logs."_s};
    case PsnLoginClient::Failure::Browser:
        return {u"Não foi possível abrir o navegador"_s,
                u"O endereço da PSN está no log. Você também pode informar o Account ID "
                u"manualmente."_s};
    case PsnLoginClient::Failure::Unknown:
        break;
    }

    return {u"Algo deu errado no login"_s, u"Tente de novo. Se continuar, veja o log."_s};
}

std::string_view textOf(const QByteArray& bytes)
{
    if (bytes.isEmpty())
    {
        return {};
    }

    return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

std::int64_t secondsOf(Clock::time_point time)
{
    return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
}

// How an account is told apart in memory and in the interface: its Base64 ID,
// or empty for the one sign-in a version 1 file kept, until the PSN names it.
std::string keyOf(const PsnAccount& account)
{
    return account.accountId ? remoteplay::formatAccountId(*account.accountId) : std::string();
}

remoteplay::PsnTokens tokensFrom(const remoteplay::PsnTokenResponse& response,
                                 std::string previousRefreshToken)
{
    return {
        .accessToken = response.accessToken,
        .refreshToken =
            response.refreshToken.empty() ? std::move(previousRefreshToken) : response.refreshToken,
        .expiry = Clock::now() + response.expiresIn,
    };
}

// What a finished request gave; the reply itself is released.
struct ReplyOutcome
{
    QByteArray body;
    int status = 0;
    bool timedOut = false;
    // No HTTP answer at all.
    bool unreachable = false;
    QString errorText;
};

ReplyOutcome takeReply(QNetworkReply* reply)
{
    ReplyOutcome outcome{
        .body = reply->readAll(),
        .status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
        .timedOut = reply->property("timedOut").toBool(),
        .unreachable = false,
        .errorText = reply->errorString(),
    };
    outcome.unreachable = outcome.status == 0 && reply->error() != QNetworkReply::NoError;
    reply->deleteLater();

    return outcome;
}

// A renewal worth trying again later: the PSN didn't refuse the refresh token.
bool transientFailure(const ReplyOutcome& outcome)
{
    return outcome.timedOut || outcome.unreachable || outcome.status >= kServerErrorStatus;
}

struct AccountName
{
    remoteplay::AccountId accountId{};
    std::string onlineId;
};

// The account a token info answer names; absent when it names none.
std::optional<AccountName> accountNamed(const QByteArray& body)
{
    const auto user = remoteplay::parseUserInfoResponse(textOf(body));

    if (!user)
    {
        return std::nullopt;
    }

    const auto accountId = remoteplay::accountIdFromUserId(user->userId);

    if (!accountId)
    {
        return std::nullopt;
    }

    return AccountName{.accountId = *accountId, .onlineId = user->onlineId};
}

} // namespace

PsnLoginClient::PsnLoginClient(SettingsController& settings,
                               std::optional<remoteplay::PsnTokenStore> store, QObject* parent)
    : QObject(parent),
      settings_(settings),
      store_(std::move(store)),
      network_(std::make_unique<QNetworkAccessManager>(this))
{
    renewal_.setSingleShot(true);
    connect(&renewal_, &QTimer::timeout, this, &PsnLoginClient::renewDueTokens);

    if (settings_.clientDuid().empty())
    {
        spdlog::warn("Without a client identifier the PSN connection can't be used");
    }

    if (!store_)
    {
        return;
    }

    accounts_ = store_->load();
    spdlog::info("{} PSN account(s) signed in on this PC", accounts_.size());

    const auto now = Clock::now();

    for (const PsnAccount& account : accounts_)
    {
        if (!account.accountId && !remoteplay::validAccessToken(account, now).empty())
        {
            identifyAccount(keyOf(account));
        }
    }

    renewDueTokens();
}

PsnLoginClient::~PsnLoginClient() = default;

PsnLoginClient::State PsnLoginClient::state() const
{
    return state_;
}

QString PsnLoginClient::failureTitle() const
{
    return failureText(failure_).title;
}

QString PsnLoginClient::failureMessage() const
{
    return failureText(failure_).message;
}

QString PsnLoginClient::accountId() const
{
    return accountId_;
}

QString PsnLoginClient::expiryText() const
{
    return expiryText_;
}

QVariantList PsnLoginClient::accountList() const
{
    const auto now = Clock::now();
    QVariantList list;

    for (const PsnAccount& account : accounts_)
    {
        const QString key = QString::fromStdString(keyOf(account));
        const bool signedIn = !remoteplay::validAccessToken(account, now).empty();

        QString name = u"Conta PSN"_s;
        QString detail = u"Confirmando a conta com a PSN…"_s;

        if (!account.onlineId.empty())
        {
            name = QString::fromStdString(account.onlineId);
        }
        else if (account.accountId)
        {
            name = u"Account ID %1"_s.arg(key);
        }

        if (account.accountId && signedIn)
        {
            detail = u"Account ID %1 · acesso válido até %2"_s.arg(
                key, formatExpiry(*account.tokens.expiry));
        }
        else if (account.accountId)
        {
            detail = u"Account ID %1 · o login expirou; entre de novo com esta conta"_s.arg(key);
        }

        list.append(QVariantMap{
            {u"accountId"_s, key},
            {u"name"_s, name},
            {u"signedIn"_s, signedIn},
            {u"detail"_s, detail},
        });
    }

    return list;
}

const std::vector<PsnAccount>& PsnLoginClient::accounts() const
{
    return accounts_;
}

std::string PsnLoginClient::accessTokenFor(const remoteplay::AccountId& accountId) const
{
    const auto account = std::ranges::find(accounts_, std::optional(accountId),
                                           &PsnAccount::accountId);

    if (account == accounts_.end())
    {
        return {};
    }

    return remoteplay::validAccessToken(*account, Clock::now());
}

void PsnLoginClient::start()
{
    const std::uint64_t attempt = ++attempt_;
    abortPending();
    failure_ = Failure::Unknown;
    accountId_.clear();
    expiryText_.clear();

    const std::string url = remoteplay::psnAuthorizeUrl(settings_.clientDuid());
    spdlog::info("Opening the PSN sign-in page");

    if (!QDesktopServices::openUrl(QUrl(QString::fromStdString(url))))
    {
        spdlog::warn("The default browser refused the PSN sign-in page");
        fail(Failure::Browser);
        return;
    }

    if (attempt != attempt_)
    {
        return;
    }

    setState(State::Waiting);
}

void PsnLoginClient::submitRedirect(const QString& text)
{
    if (state_ == State::Exchanging)
    {
        return;
    }

    const remoteplay::Redirect redirect = remoteplay::parseRedirect(text.toStdString());

    switch (redirect.status)
    {
    case remoteplay::RedirectStatus::Code:
        exchangeCode(redirect.code);
        return;
    case remoteplay::RedirectStatus::AccessDenied:
        fail(Failure::AccessDenied);
        return;
    case remoteplay::RedirectStatus::Rejected:
        spdlog::warn("The PSN sign-in ended with error '{}'", redirect.error);
        fail(Failure::Rejected);
        return;
    case remoteplay::RedirectStatus::Malformed:
        break;
    }

    fail(Failure::MalformedRedirect);
}

void PsnLoginClient::reset()
{
    ++attempt_;
    abortPending();
    failure_ = Failure::Unknown;
    accountId_.clear();
    expiryText_.clear();
    setState(State::Idle);
}

void PsnLoginClient::forget(const QString& accountId)
{
    const std::string key = accountId.toStdString();
    const auto removed = std::erase_if(accounts_, [&key](const PsnAccount& account)
                                       { return keyOf(account) == key; });

    if (removed == 0)
    {
        return;
    }

    spdlog::info("A PSN account was forgotten on this PC");

    if (accountId_ == accountId)
    {
        reset();
    }

    commitAccounts();
    scheduleRenewal();
}

void PsnLoginClient::exchangeCode(const std::string& code)
{
    const std::uint64_t attempt = ++attempt_;
    abortPending();
    failure_ = Failure::Unknown;
    spdlog::info("Exchanging the PSN redirect code for tokens");
    setState(State::Exchanging);

    QNetworkReply* reply = postToken(remoteplay::authorizationCodeBody(code));
    pending_ = reply;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, attempt] { onSignInTokenReply(reply, attempt); });
}

void PsnLoginClient::onSignInTokenReply(QNetworkReply* reply, std::uint64_t attempt)
{
    if (pending_ == reply)
    {
        pending_ = nullptr;
    }

    const ReplyOutcome outcome = takeReply(reply);

    if (attempt != attempt_)
    {
        return;
    }

    if (outcome.timedOut)
    {
        spdlog::warn("The PSN token request timed out");
        fail(Failure::Network);
        return;
    }

    if (outcome.unreachable)
    {
        spdlog::warn("The PSN token request failed: {}", outcome.errorText.toStdString());
        fail(Failure::Network);
        return;
    }

    if (outcome.status == kBadRequestStatus)
    {
        spdlog::warn("The PSN refused the authorization code (HTTP 400)");
        fail(Failure::ExpiredCode);
        return;
    }

    if (outcome.status != kOkStatus)
    {
        spdlog::warn("The PSN token request failed (HTTP {})", outcome.status);
        fail(outcome.status >= kServerErrorStatus ? Failure::Server : Failure::Rejected);
        return;
    }

    const auto tokens = remoteplay::parseTokenResponse(textOf(outcome.body));

    if (!tokens || tokens->refreshToken.empty())
    {
        spdlog::warn("The PSN token response has no usable tokens");
        fail(Failure::MalformedResponse);
        return;
    }

    signIn_ = tokensFrom(*tokens, {});

    QNetworkReply* userReply = getUserInfo(signIn_.accessToken);
    pending_ = userReply;
    connect(userReply, &QNetworkReply::finished, this,
            [this, userReply, attempt] { onSignInUserReply(userReply, attempt); });
}

void PsnLoginClient::onSignInUserReply(QNetworkReply* reply, std::uint64_t attempt)
{
    if (pending_ == reply)
    {
        pending_ = nullptr;
    }

    const ReplyOutcome outcome = takeReply(reply);

    if (attempt != attempt_)
    {
        return;
    }

    if (outcome.timedOut || outcome.unreachable)
    {
        spdlog::warn("The PSN account request failed: {}",
                     outcome.timedOut ? std::string("timed out")
                                      : outcome.errorText.toStdString());
        fail(Failure::Network);
        return;
    }

    if (outcome.status != kOkStatus)
    {
        spdlog::warn("The PSN refused the account request (HTTP {})", outcome.status);
        fail(outcome.status >= kServerErrorStatus ? Failure::Server : Failure::Rejected);
        return;
    }

    const std::optional<AccountName> named = accountNamed(outcome.body);

    if (!named)
    {
        spdlog::warn("The PSN account response has no usable user ID");
        fail(Failure::MalformedResponse);
        return;
    }

    succeed({.accountId = named->accountId, .onlineId = named->onlineId, .tokens = signIn_});
}

void PsnLoginClient::succeed(PsnAccount account)
{
    const QString key = QString::fromStdString(keyOf(account));
    const Clock::time_point expiry = *account.tokens.expiry;
    accounts_ = remoteplay::withSignIn(std::move(accounts_), std::move(account));

    if (!commitAccounts())
    {
        fail(Failure::Storage);
        return;
    }

    accountId_ = key;
    expiryText_ = formatExpiry(expiry);
    spdlog::info("PSN sign-in completed; {} account(s) signed in, the new access token expires "
                 "at {}",
                 accounts_.size(), expiryText_.toStdString());
    scheduleRenewal();
    setState(State::Succeeded);
}

void PsnLoginClient::fail(Failure failure)
{
    failure_ = failure;

    if (state_ == State::Failed)
    {
        emit stateChanged();
        return;
    }

    setState(State::Failed);
}

void PsnLoginClient::setState(State state)
{
    if (state_ == state)
    {
        return;
    }

    state_ = state;
    emit stateChanged();
}

void PsnLoginClient::abortPending()
{
    if (pending_.isNull())
    {
        return;
    }

    QNetworkReply* reply = pending_;
    pending_.clear();
    reply->abort();
}

void PsnLoginClient::scheduleRenewal()
{
    std::optional<Clock::time_point> next;

    for (const PsnAccount& account : accounts_)
    {
        if (!account.tokens.expiry || busy_.contains(keyOf(account)))
        {
            continue;
        }

        const Clock::time_point renewal = *account.tokens.expiry - kRenewalMargin;

        if (!next || renewal < *next)
        {
            next = renewal;
        }
    }

    if (!next)
    {
        renewal_.stop();
        return;
    }

    const auto untilRenewal =
        std::chrono::duration_cast<std::chrono::milliseconds>(*next - Clock::now());
    const auto wait = std::max(untilRenewal, std::chrono::milliseconds(0));
    renewal_.start(static_cast<int>(wait.count()));
}

void PsnLoginClient::renewDueTokens()
{
    const auto now = Clock::now();
    std::vector<std::string> due;

    for (const PsnAccount& account : accounts_)
    {
        const bool expiring =
            !account.tokens.expiry || *account.tokens.expiry - kRenewalMargin <= now;

        if (expiring && !busy_.contains(keyOf(account)))
        {
            due.push_back(keyOf(account));
        }
    }

    for (const std::string& key : due)
    {
        refreshAccount(key);
    }

    scheduleRenewal();
}

void PsnLoginClient::refreshAccount(const std::string& key)
{
    const PsnAccount* account = findAccount(key);

    if (account == nullptr)
    {
        return;
    }

    busy_.insert(key);
    spdlog::info("Renewing a PSN sign-in");

    QNetworkReply* reply = postToken(remoteplay::refreshTokenBody(account->tokens.refreshToken));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, key] { onRefreshReply(reply, key); });
}

void PsnLoginClient::onRefreshReply(QNetworkReply* reply, const std::string& key)
{
    const ReplyOutcome outcome = takeReply(reply);
    busy_.erase(key);
    PsnAccount* account = findAccount(key);

    if (account == nullptr)
    {
        return;
    }

    if (transientFailure(outcome))
    {
        spdlog::warn("Renewing a PSN sign-in failed (HTTP {}, {}); trying again in a minute",
                     outcome.status,
                     outcome.timedOut ? std::string("timed out") : outcome.errorText.toStdString());
        renewal_.start(kRenewalRetryMs);
        return;
    }

    if (outcome.status != kOkStatus)
    {
        spdlog::warn("The PSN refused to renew a sign-in (HTTP {}); it must be signed in again",
                     outcome.status);
        // Without an expiry it no longer sets the renewal timer, so it isn't
        // renewed again at once; it is tried only alongside the others.
        account->tokens.expiry.reset();
        commitAccounts();
        scheduleRenewal();
        return;
    }

    const auto tokens = remoteplay::parseTokenResponse(textOf(outcome.body));

    if (!tokens)
    {
        spdlog::warn("The PSN's renewal answer has no usable tokens; trying again in a minute");
        renewal_.start(kRenewalRetryMs);
        return;
    }

    account->tokens = tokensFrom(*tokens, account->tokens.refreshToken);
    spdlog::info("A PSN sign-in was renewed until {}",
                 formatExpiry(*account->tokens.expiry).toStdString());

    if (!account->accountId)
    {
        identifyAccount(key);
    }

    commitAccounts();
    scheduleRenewal();
}

void PsnLoginClient::identifyAccount(const std::string& key)
{
    const PsnAccount* account = findAccount(key);

    if (account == nullptr || busy_.contains(key))
    {
        return;
    }

    busy_.insert(key);
    QNetworkReply* reply = getUserInfo(account->tokens.accessToken);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, key] { onIdentifyReply(reply, key); });
}

void PsnLoginClient::onIdentifyReply(QNetworkReply* reply, const std::string& key)
{
    const ReplyOutcome outcome = takeReply(reply);
    busy_.erase(key);
    PsnAccount* account = findAccount(key);

    if (account == nullptr)
    {
        return;
    }

    const std::optional<AccountName> named =
        outcome.status == kOkStatus ? accountNamed(outcome.body) : std::nullopt;

    if (!named)
    {
        spdlog::warn("The PSN didn't say whose an earlier sign-in is (HTTP {}); asking again "
                     "after its next renewal",
                     outcome.status);
        return;
    }

    const bool alreadySignedIn =
        std::ranges::contains(accounts_, std::optional(named->accountId), &PsnAccount::accountId);

    if (alreadySignedIn)
    {
        std::erase_if(accounts_, [](const PsnAccount& signIn) { return !signIn.accountId; });
    }
    else
    {
        account->accountId = named->accountId;
        account->onlineId = named->onlineId;
    }

    spdlog::info("An earlier PSN sign-in now knows its account");
    commitAccounts();
}

PsnAccount* PsnLoginClient::findAccount(const std::string& key)
{
    const auto account = std::ranges::find_if(accounts_, [&key](const PsnAccount& candidate)
                                              { return keyOf(candidate) == key; });

    return account == accounts_.end() ? nullptr : &*account;
}

QNetworkReply* PsnLoginClient::postToken(const std::string& body)
{
    QNetworkRequest request{QUrl(QString::fromStdString(std::string(remoteplay::kPsnTokenUrl)))};
    request.setRawHeader("Authorization",
                         QByteArray::fromStdString(remoteplay::psnBasicAuthHeader()));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));

    QNetworkReply* reply = network_->post(request, QByteArray::fromStdString(body));
    watchTimeout(reply);

    return reply;
}

QNetworkReply* PsnLoginClient::getUserInfo(const std::string& accessToken)
{
    const std::string url = std::format("{}/{}", remoteplay::kPsnTokenUrl, accessToken);
    QNetworkRequest request{QUrl(QString::fromStdString(url))};
    request.setRawHeader("Authorization",
                         QByteArray::fromStdString(remoteplay::psnBasicAuthHeader()));

    QNetworkReply* reply = network_->get(request);
    watchTimeout(reply);

    return reply;
}

void PsnLoginClient::watchTimeout(QNetworkReply* reply)
{
    auto* timer = new QTimer(reply);
    timer->setSingleShot(true);
    timer->setInterval(kRequestTimeoutMs);
    connect(timer, &QTimer::timeout, reply, [reply] {
        if (reply->isFinished())
        {
            return;
        }

        reply->setProperty("timedOut", true);
        reply->abort();
    });
    timer->start();
}

bool PsnLoginClient::commitAccounts()
{
    std::optional<Clock::time_point> soonest;

    for (const PsnAccount& account : accounts_)
    {
        if (account.tokens.expiry && (!soonest || *account.tokens.expiry < *soonest))
        {
            soonest = account.tokens.expiry;
        }
    }

    if (accounts_.empty())
    {
        settings_.recordPsnSignOut();
    }
    else
    {
        settings_.recordPsnSignIn(soonest ? std::optional(secondsOf(*soonest)) : std::nullopt);
    }

    emit accountsChanged();

    if (!store_)
    {
        return true;
    }

    if (const auto saved = store_->save(accounts_); !saved)
    {
        spdlog::error("Cannot save the PSN sign-ins: {}", saved.error());
        return false;
    }

    return true;
}

QString PsnLoginClient::formatExpiry(Clock::time_point time)
{
    const QDateTime dateTime = QDateTime::fromSecsSinceEpoch(secondsOf(time));
    const QLocale locale(QLocale::Portuguese, QLocale::Brazil);

    return locale.toString(dateTime, QStringLiteral("dd/MM/yyyy 'às' HH:mm"));
}

} // namespace mfplay::app
