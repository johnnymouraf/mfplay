#include "app/PsnDevicesClient.h"

#include <QMetaObject>

#include <utility>

#include <spdlog/spdlog.h>

namespace mfplay::app
{

namespace
{

// Runs on the worker thread; an account whose listing fails is left out.
std::optional<std::vector<remoteplay::PsnDevice>> listAll(
    const std::vector<PsnDevicesClient::Account>& accounts)
{
    std::vector<std::vector<remoteplay::PsnDevice>> listings;

    for (const PsnDevicesClient::Account& account : accounts)
    {
        auto devices = remoteplay::listPsnDevices(account.accessToken);

        if (!devices)
        {
            spdlog::warn("An account's PS5 list is unavailable: {}", devices.error());
            continue;
        }

        for (remoteplay::PsnDevice& device : *devices)
        {
            device.account = account.accountId;
        }

        listings.push_back(std::move(*devices));
    }

    if (listings.empty())
    {
        return std::nullopt;
    }

    return remoteplay::mergePsnListings(listings);
}

} // namespace

PsnDevicesClient::PsnDevicesClient(QObject* parent) : QObject(parent) {}

PsnDevicesClient::~PsnDevicesClient() = default;

void PsnDevicesClient::refresh(std::vector<Account> accounts)
{
    if (accounts.empty())
    {
        return;
    }

    if (running_)
    {
        pending_ = std::move(accounts);
        return;
    }

    start(std::move(accounts));
}

void PsnDevicesClient::start(std::vector<Account> accounts)
{
    running_ = true;

    worker_ = std::jthread([this, accounts = std::move(accounts)] {
        auto devices = listAll(accounts);

        QMetaObject::invokeMethod(
            this, [this, devices = std::move(devices)]() mutable { finish(std::move(devices)); },
            Qt::QueuedConnection);
    });
}

void PsnDevicesClient::finish(std::optional<std::vector<remoteplay::PsnDevice>> devices)
{
    running_ = false;

    if (devices)
    {
        spdlog::info("The PSN lists {} PS5 with Remote Play on", devices->size());
        emit devicesListed(std::move(*devices));
    }

    if (pending_)
    {
        start(*std::exchange(pending_, std::nullopt));
    }
}

} // namespace mfplay::app
