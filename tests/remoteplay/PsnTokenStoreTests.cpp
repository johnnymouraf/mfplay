#include "remoteplay/Base64.h"
#include "remoteplay/PsnTokenStore.h"
#include "remoteplay/SecretProtector.h"

#include <format>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace mfplay::remoteplay;

namespace
{

// Made-up tokens, IDs and names; real ones never go into the repository.
std::vector<PsnAccount> fakeAccounts()
{
    const PsnAccount main{
        .accountId = AccountId{1, 2, 3, 4, 5, 6, 7, 8},
        .onlineId = "fake-player-one",
        .tokens =
            {
                .accessToken = "access-token-fake-1",
                .refreshToken = "refresh-token-fake-2",
                .expiry = Clock::time_point(std::chrono::seconds(1'792'000'000)),
            },
    };
    const PsnAccount second{
        .accountId = AccountId{8, 7, 6, 5, 4, 3, 2, 1},
        .onlineId = {},
        .tokens =
            {
                .accessToken = "access-token-fake-3",
                .refreshToken = "refresh-token-fake-4",
                .expiry = std::nullopt,
            },
    };

    return {main, second};
}

SecretResult refuse(std::span<const std::uint8_t>)
{
    return std::unexpected(std::string("refused"));
}

SecretResult passThrough(std::span<const std::uint8_t> bytes)
{
    return SecretBytes(bytes.begin(), bytes.end());
}

SecretProtector passThroughProtector()
{
    return SecretProtector{.protect = passThrough, .unprotect = passThrough};
}

SecretProtector refusingProtector()
{
    return SecretProtector{.protect = refuse, .unprotect = refuse};
}

std::span<const std::uint8_t> bytesOf(std::string_view text)
{
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

} // namespace

TEST_CASE("The token store gives back every account it saved")
{
    const std::vector<PsnAccount> accounts = fakeAccounts();
    const SecretProtector protector = passThroughProtector();
    std::stringstream stream;

    REQUIRE(writePsnAccounts(accounts, stream, protector));
    const auto loaded = readPsnAccounts(stream, protector);

    REQUIRE(loaded);
    CHECK(*loaded == accounts);
}

TEST_CASE("The token store keeps the tokens, IDs and names encrypted on disk")
{
    const std::vector<PsnAccount> accounts = fakeAccounts();
    const PsnAccount& main = accounts.front();
    std::stringstream stream;

    REQUIRE(writePsnAccounts(accounts, stream, platformSecretProtector()));
    const std::string text = stream.str();

    CHECK(text.find("\"accessToken\"") != std::string::npos);
    CHECK(text.find(main.tokens.accessToken) == std::string::npos);
    CHECK(text.find(main.tokens.refreshToken) == std::string::npos);
    CHECK(text.find(main.onlineId) == std::string::npos);
    CHECK(text.find(encodeBase64(bytesOf(main.tokens.accessToken))) == std::string::npos);
    CHECK(text.find(encodeBase64(*main.accountId)) == std::string::npos);
}

TEST_CASE("The token store writes nothing when a secret can't be encrypted")
{
    std::stringstream stream;

    CHECK_FALSE(writePsnAccounts(fakeAccounts(), stream, refusingProtector()));
    CHECK(stream.str().empty());
}

TEST_CASE("The token store refuses a file it can't decrypt")
{
    std::stringstream stream;
    REQUIRE(writePsnAccounts(fakeAccounts(), stream, passThroughProtector()));

    CHECK_FALSE(readPsnAccounts(stream, refusingProtector()));
}

TEST_CASE("The token store rejects a corrupt, foreign or incomplete file")
{
    const SecretProtector protector = passThroughProtector();

    for (const std::string& text :
         {std::string("not json"), std::string(R"({"version":3,"accounts":[]})"),
          std::string(R"({"version":2})"),
          std::string(R"({"version":2,"accounts":[{"accessToken":"eA=="}]})")})
    {
        std::istringstream input(text);
        CHECK_FALSE(readPsnAccounts(input, protector));
    }
}

TEST_CASE("The token store reads the single sign-in of version 1 as an account without its ID")
{
    const std::string accessToken = encodeBase64(bytesOf("access-token-fake-1"));
    const std::string refreshToken = encodeBase64(bytesOf("refresh-token-fake-2"));
    const std::string text = std::format(
        R"({{"version":1,"accessToken":"{}","refreshToken":"{}"}})", accessToken, refreshToken);
    std::istringstream input(text);

    const auto loaded = readPsnAccounts(input, passThroughProtector());

    REQUIRE(loaded);
    REQUIRE(loaded->size() == 1);
    CHECK_FALSE(loaded->front().accountId.has_value());
    CHECK(loaded->front().tokens.accessToken == "access-token-fake-1");
    CHECK(loaded->front().tokens.refreshToken == "refresh-token-fake-2");
}

TEST_CASE("The token store saves an empty list once every account is forgotten")
{
    const SecretProtector protector = passThroughProtector();
    std::stringstream stream;

    REQUIRE(writePsnAccounts({}, stream, protector));
    const auto loaded = readPsnAccounts(stream, protector);

    REQUIRE(loaded);
    CHECK(loaded->empty());
}
