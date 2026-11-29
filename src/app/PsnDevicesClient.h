#pragma once

#include "remoteplay/AccountId.h"
#include "remoteplay/PsnDevices.h"

#include <QObject>

#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace mfplay::app
{

// Lists the signed-in accounts' PS5s on a worker thread, since the PSN answers
// over blocking HTTP.
class PsnDevicesClient : public QObject
{
    Q_OBJECT

public:
    // An account to list, with its valid access token.
    struct Account
    {
        remoteplay::AccountId accountId{};
        std::string accessToken;
    };

    explicit PsnDevicesClient(QObject* parent = nullptr);
    ~PsnDevicesClient() override;

    // Lists these accounts; asked while a listing runs, it lists again with the
    // latest accounts once that one ends.
    void refresh(std::vector<Account> accounts);

signals:
    // Every account's PS5s, from the accounts whose listing succeeded; when
    // none did, nothing is announced and the last list stays.
    void devicesListed(std::vector<mfplay::remoteplay::PsnDevice> devices);

private:
    void start(std::vector<Account> accounts);
    void finish(std::optional<std::vector<remoteplay::PsnDevice>> devices);

    std::jthread worker_;
    bool running_ = false;
    std::optional<std::vector<Account>> pending_;
};

} // namespace mfplay::app
