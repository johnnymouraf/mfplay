#pragma once

#include "remoteplay/PsnAccounts.h"
#include "remoteplay/SecretProtector.h"

#include <expected>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace mfplay::remoteplay
{

// Version 1 held a single sign-in, without its account.
inline constexpr int kPsnTokenFileVersion = 2;

// Reads psn.json, in either version. A secret that can't be decrypted (a file
// copied from another user or PC) makes the whole file unreadable.
[[nodiscard]] std::expected<std::vector<PsnAccount>, std::string> readPsnAccounts(
    std::istream& input, const SecretProtector& protector);

// Writes psn.json with every token, expiry and account ID encrypted. Writes
// nothing when one of them can't be encrypted.
[[nodiscard]] std::expected<void, std::string> writePsnAccounts(
    const std::vector<PsnAccount>& accounts, std::ostream& output,
    const SecretProtector& protector);

// psn.json on disk.
class PsnTokenStore
{
public:
    PsnTokenStore(std::filesystem::path path, SecretProtector protector);

    // A missing or unreadable file gives no accounts.
    [[nodiscard]] std::vector<PsnAccount> load() const;

    // Replaces the file through a temporary one, so a failure leaves the old
    // file whole.
    [[nodiscard]] std::expected<void, std::string> save(
        const std::vector<PsnAccount>& accounts) const;

private:
    std::filesystem::path path_;
    SecretProtector protector_;
};

} // namespace mfplay::remoteplay
