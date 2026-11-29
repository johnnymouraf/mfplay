#pragma once

#include "remoteplay/AccountId.h"
#include "remoteplay/Console.h"

#include <optional>
#include <string>
#include <vector>

namespace mfplay::remoteplay
{

// A sign-in's OAuth tokens and when the access token expires.
struct PsnTokens
{
    std::string accessToken;
    std::string refreshToken;
    std::optional<Clock::time_point> expiry;

    bool operator==(const PsnTokens&) const = default;
};

// A PSN account signed in on this PC.
struct PsnAccount
{
    // Absent for the sign-in a version 1 psn.json kept, until the PSN tells it.
    std::optional<AccountId> accountId;
    // The account's PSN name; empty when the PSN didn't give it.
    std::string onlineId;
    PsnTokens tokens;

    bool operator==(const PsnAccount&) const = default;
};

// Puts a sign-in first, replacing any earlier one of the same account.
[[nodiscard]] std::vector<PsnAccount> withSignIn(std::vector<PsnAccount> accounts,
                                                 PsnAccount signIn);

// The access token while it hasn't expired at `now`; empty otherwise.
[[nodiscard]] std::string validAccessToken(const PsnAccount& account, Clock::time_point now);

} // namespace mfplay::remoteplay
