#include "remoteplay/PsnAccounts.h"

#include <algorithm>
#include <utility>

namespace mfplay::remoteplay
{

std::vector<PsnAccount> withSignIn(std::vector<PsnAccount> accounts, PsnAccount signIn)
{
    if (signIn.accountId)
    {
        std::erase_if(accounts, [&signIn](const PsnAccount& account)
                      { return account.accountId == signIn.accountId; });
    }

    accounts.insert(accounts.begin(), std::move(signIn));
    return accounts;
}

std::string validAccessToken(const PsnAccount& account, Clock::time_point now)
{
    const bool valid = account.tokens.expiry && now < *account.tokens.expiry;

    return valid ? account.tokens.accessToken : std::string();
}

} // namespace mfplay::remoteplay
