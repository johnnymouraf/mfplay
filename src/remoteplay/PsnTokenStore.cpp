#include "remoteplay/PsnTokenStore.h"

#include "core/Files.h"
#include "remoteplay/Base64.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <fstream>
#include <istream>
#include <ostream>
#include <span>
#include <sstream>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace mfplay::remoteplay
{

namespace
{

using Json = nlohmann::ordered_json;

constexpr int kJsonIndent = 2;
// The file's version before it kept more than one sign-in.
constexpr int kSingleSignInVersion = 1;
constexpr std::size_t kExpiryBytes = 8;
constexpr std::uint32_t kBitsPerByte = 8U;
constexpr std::uint64_t kByteMask = 0xFFU;

std::span<const std::uint8_t> bytesOf(std::string_view text)
{
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

std::expected<std::string, std::string> sealBytes(std::span<const std::uint8_t> bytes,
                                                  const SecretProtector& protector)
{
    const auto sealed = protector.protect(bytes);

    if (!sealed)
    {
        return std::unexpected(sealed.error());
    }

    return encodeBase64(*sealed);
}

SecretResult openBytes(const std::string& text, const SecretProtector& protector)
{
    const auto sealed = decodeBase64(text);

    if (!sealed)
    {
        return std::unexpected(std::string("not Base64"));
    }

    return protector.unprotect(*sealed);
}

std::expected<std::string, std::string> openText(const std::string& text,
                                                 const SecretProtector& protector)
{
    const auto plain = openBytes(text, protector);

    if (!plain)
    {
        return std::unexpected(plain.error());
    }

    return std::string(plain->begin(), plain->end());
}

std::expected<AccountId, std::string> openAccountId(const std::string& text,
                                                    const SecretProtector& protector)
{
    const auto plain = openBytes(text, protector);

    if (!plain)
    {
        return std::unexpected(plain.error());
    }

    if (plain->size() != kAccountIdSize)
    {
        return std::unexpected(std::string("wrong size"));
    }

    AccountId accountId{};
    std::ranges::copy(*plain, accountId.begin());
    return accountId;
}

std::expected<std::string, std::string> sealExpiry(Clock::time_point time,
                                                   const SecretProtector& protector)
{
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch());
    const auto value = static_cast<std::uint64_t>(seconds.count());
    std::array<std::uint8_t, kExpiryBytes> bytes{};

    for (std::size_t index = 0; index < kExpiryBytes; ++index)
    {
        bytes.at(index) =
            static_cast<std::uint8_t>((value >> (kBitsPerByte * index)) & kByteMask);
    }

    return sealBytes(bytes, protector);
}

std::expected<Clock::time_point, std::string> openExpiry(const std::string& text,
                                                         const SecretProtector& protector)
{
    const auto plain = openBytes(text, protector);

    if (!plain)
    {
        return std::unexpected(plain.error());
    }

    if (plain->size() != kExpiryBytes)
    {
        return std::unexpected(std::string("wrong size"));
    }

    std::uint64_t value = 0;

    for (std::size_t index = 0; index < kExpiryBytes; ++index)
    {
        value |= static_cast<std::uint64_t>(plain->at(index)) << (kBitsPerByte * index);
    }

    return Clock::time_point(std::chrono::seconds(static_cast<std::int64_t>(value)));
}

std::expected<PsnTokens, std::string> tokensFromJson(const Json& entry,
                                                     const SecretProtector& protector)
{
    if (!entry.is_object() || !entry.contains("accessToken") || !entry.contains("refreshToken"))
    {
        return std::unexpected(std::string("a sign-in without its tokens"));
    }

    const auto accessToken = openText(entry.at("accessToken").get<std::string>(), protector);

    if (!accessToken)
    {
        return std::unexpected(accessToken.error());
    }

    const auto refreshToken = openText(entry.at("refreshToken").get<std::string>(), protector);

    if (!refreshToken)
    {
        return std::unexpected(refreshToken.error());
    }

    PsnTokens tokens{
        .accessToken = *accessToken,
        .refreshToken = *refreshToken,
        .expiry = std::nullopt,
    };

    if (entry.contains("expiry"))
    {
        const auto expiry = openExpiry(entry.at("expiry").get<std::string>(), protector);

        if (!expiry)
        {
            return std::unexpected(expiry.error());
        }

        tokens.expiry = *expiry;
    }

    return tokens;
}

std::expected<PsnAccount, std::string> accountFromJson(const Json& entry,
                                                       const SecretProtector& protector)
{
    const auto tokens = tokensFromJson(entry, protector);

    if (!tokens)
    {
        return std::unexpected(tokens.error());
    }

    PsnAccount account{.accountId = std::nullopt, .onlineId = {}, .tokens = *tokens};

    if (entry.contains("accountId"))
    {
        const auto accountId = openAccountId(entry.at("accountId").get<std::string>(), protector);

        if (!accountId)
        {
            return std::unexpected(accountId.error());
        }

        account.accountId = *accountId;
    }

    if (entry.contains("onlineId"))
    {
        const auto onlineId = openText(entry.at("onlineId").get<std::string>(), protector);

        if (!onlineId)
        {
            return std::unexpected(onlineId.error());
        }

        account.onlineId = *onlineId;
    }

    return account;
}

std::expected<std::vector<PsnAccount>, std::string> accountsFromJson(
    const Json& root, const SecretProtector& protector)
{
    if (!root.is_object() || !root.contains("version"))
    {
        return std::unexpected(std::string("not a MFPlay token file"));
    }

    const int version = root.at("version").get<int>();

    if (version == kSingleSignInVersion)
    {
        const auto tokens = tokensFromJson(root, protector);

        if (!tokens)
        {
            return std::unexpected(tokens.error());
        }

        const PsnAccount single{.accountId = std::nullopt, .onlineId = {}, .tokens = *tokens};
        return std::vector<PsnAccount>{single};
    }

    if (version != kPsnTokenFileVersion)
    {
        return std::unexpected(std::format("unsupported version {}", version));
    }

    if (!root.contains("accounts") || !root.at("accounts").is_array())
    {
        return std::unexpected(std::string("no account list"));
    }

    std::vector<PsnAccount> accounts;

    for (const Json& entry : root.at("accounts"))
    {
        auto account = accountFromJson(entry, protector);

        if (!account)
        {
            return std::unexpected(account.error());
        }

        accounts.push_back(std::move(*account));
    }

    return accounts;
}

std::expected<Json, std::string> accountToJson(const PsnAccount& account,
                                               const SecretProtector& protector)
{
    const PsnTokens& tokens = account.tokens;

    if (tokens.accessToken.empty() || tokens.refreshToken.empty())
    {
        return std::unexpected(std::string("a sign-in without its tokens"));
    }

    const auto accessToken = sealBytes(bytesOf(tokens.accessToken), protector);

    if (!accessToken)
    {
        return std::unexpected(accessToken.error());
    }

    const auto refreshToken = sealBytes(bytesOf(tokens.refreshToken), protector);

    if (!refreshToken)
    {
        return std::unexpected(refreshToken.error());
    }

    Json entry{
        {"accessToken", *accessToken},
        {"refreshToken", *refreshToken},
    };

    if (tokens.expiry)
    {
        const auto expiry = sealExpiry(*tokens.expiry, protector);

        if (!expiry)
        {
            return std::unexpected(expiry.error());
        }

        entry["expiry"] = *expiry;
    }

    if (account.accountId)
    {
        const auto accountId = sealBytes(*account.accountId, protector);

        if (!accountId)
        {
            return std::unexpected(accountId.error());
        }

        entry["accountId"] = *accountId;
    }

    if (!account.onlineId.empty())
    {
        const auto onlineId = sealBytes(bytesOf(account.onlineId), protector);

        if (!onlineId)
        {
            return std::unexpected(onlineId.error());
        }

        entry["onlineId"] = *onlineId;
    }

    return entry;
}

} // namespace

std::expected<std::vector<PsnAccount>, std::string> readPsnAccounts(
    std::istream& input, const SecretProtector& protector)
{
    const Json root = Json::parse(input, nullptr, false);

    if (root.is_discarded())
    {
        return std::unexpected(std::string("not valid JSON"));
    }

    try
    {
        return accountsFromJson(root, protector);
    }
    catch (const Json::exception& exception)
    {
        return std::unexpected(std::string("unexpected content: ") + exception.what());
    }
}

std::expected<void, std::string> writePsnAccounts(const std::vector<PsnAccount>& accounts,
                                                  std::ostream& output,
                                                  const SecretProtector& protector)
{
    Json entries = Json::array();

    for (const PsnAccount& account : accounts)
    {
        auto entry = accountToJson(account, protector);

        if (!entry)
        {
            return std::unexpected(entry.error());
        }

        entries.push_back(std::move(*entry));
    }

    const Json root{
        {"version", kPsnTokenFileVersion},
        {"accounts", std::move(entries)},
    };

    output << root.dump(kJsonIndent) << '\n';

    if (!output)
    {
        return std::unexpected(std::string("cannot write the sign-ins"));
    }

    return {};
}

PsnTokenStore::PsnTokenStore(std::filesystem::path path, SecretProtector protector)
    : path_(std::move(path)), protector_(std::move(protector))
{
}

std::vector<PsnAccount> PsnTokenStore::load() const
{
    std::error_code error;

    if (!std::filesystem::exists(path_, error))
    {
        return {};
    }

    std::ifstream input(path_, std::ios::binary);

    if (!input)
    {
        spdlog::error("Cannot open {}", path_.string());
        return {};
    }

    auto accounts = readPsnAccounts(input, protector_);

    if (!accounts)
    {
        spdlog::warn("{} is unreadable ({}); the PSN sign-ins are forgotten", path_.string(),
                     accounts.error());
        return {};
    }

    return std::move(*accounts);
}

std::expected<void, std::string> PsnTokenStore::save(const std::vector<PsnAccount>& accounts) const
{
    std::ostringstream buffer;

    if (auto written = writePsnAccounts(accounts, buffer, protector_); !written)
    {
        return std::unexpected(written.error());
    }

    return core::replaceFile(path_, buffer.str());
}

} // namespace mfplay::remoteplay
