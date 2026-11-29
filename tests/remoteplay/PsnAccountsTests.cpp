#include "remoteplay/PsnAccounts.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace mfplay::remoteplay;

namespace
{

const Clock::time_point kNow{std::chrono::seconds(1'792'000'000)};

// Made-up IDs and tokens; real ones never go into the repository.
PsnAccount fakeAccount(std::uint8_t id, std::string accessToken)
{
    return PsnAccount{
        .accountId = AccountId{id, 0, 0, 0, 0, 0, 0, 1},
        .onlineId = {},
        .tokens =
            {
                .accessToken = std::move(accessToken),
                .refreshToken = "refresh-token-fake",
                .expiry = kNow + std::chrono::hours(1),
            },
    };
}

} // namespace

TEST_CASE("A new sign-in comes first and keeps the other accounts")
{
    const std::vector<PsnAccount> accounts = withSignIn({fakeAccount(1, "first")},
                                                        fakeAccount(2, "second"));

    REQUIRE(accounts.size() == 2);
    CHECK(accounts.at(0).tokens.accessToken == "second");
    CHECK(accounts.at(1).tokens.accessToken == "first");
}

TEST_CASE("Signing in again with an account replaces its earlier sign-in")
{
    const std::vector<PsnAccount> accounts =
        withSignIn({fakeAccount(1, "old"), fakeAccount(2, "other")}, fakeAccount(1, "new"));

    REQUIRE(accounts.size() == 2);
    CHECK(accounts.at(0).tokens.accessToken == "new");
    CHECK(accounts.at(1).tokens.accessToken == "other");
}

TEST_CASE("An access token is valid only until it expires")
{
    PsnAccount account = fakeAccount(1, "token");

    CHECK(validAccessToken(account, kNow) == "token");
    CHECK(validAccessToken(account, kNow + std::chrono::hours(2)).empty());

    account.tokens.expiry = std::nullopt;
    CHECK(validAccessToken(account, kNow).empty());
}
