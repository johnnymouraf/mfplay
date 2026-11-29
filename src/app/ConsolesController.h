#pragma once

#include "app/ConsoleListModel.h"
#include "app/PairingController.h"
#include "app/PsnDevicesClient.h"
#include "remoteplay/Console.h"
#include "remoteplay/ConsoleMerge.h"
#include "remoteplay/ConsoleRegistration.h"
#include "remoteplay/ConsoleStore.h"
#include "remoteplay/PsnConnection.h"
#include "remoteplay/StreamRole.h"

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtQmlIntegration>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mfplay::remoteplay
{
class ConsoleDiscovery;
}

namespace mfplay::app
{

class StreamController;

// The consoles the home screen lists, saved and answering, and the actions
// on them.
class ConsolesController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by main()")

    Q_PROPERTY(ConsoleListModel* model READ model CONSTANT)
    Q_PROPERTY(DiscoveryStatus discoveryStatus READ discoveryStatus NOTIFY discoveryStatusChanged)
    Q_PROPERTY(PairingController* pairing READ pairing CONSTANT)
    Q_PROPERTY(bool psnSignedIn READ psnSignedIn NOTIFY psnSignedInChanged)
    Q_PROPERTY(QString savedAccountId READ savedAccountId NOTIFY savedAccountIdChanged)

public:
    enum class DiscoveryStatus
    {
        Searching,
        NoNetwork,
        Failed,
        Unavailable,
    };
    Q_ENUM(DiscoveryStatus)

    // Without a store, nothing is remembered after the app closes.
    ConsolesController(bool remotePlayReady, std::optional<remoteplay::ConsoleStore> store,
                       StreamController& stream, PsnLoginClient& psnLogin,
                       QObject* parent = nullptr);
    ~ConsolesController() override;

    [[nodiscard]] ConsoleListModel* model();
    [[nodiscard]] DiscoveryStatus discoveryStatus() const;
    [[nodiscard]] PairingController* pairing();
    // Whether a valid PSN sign-in is on hand, which playing over the internet
    // needs.
    [[nodiscard]] bool psnSignedIn() const;
    // The account ID last used to pair, in Base64, to offer it again.
    [[nodiscard]] QString savedAccountId() const;

    // Where and how to pair the console of a card.
    struct PairingTarget
    {
        std::string address;
        int target = 0;
    };
    [[nodiscard]] std::optional<PairingTarget> pairingTarget(const QString& key) const;
    // The PSN device identifier of a paired console the account's PS5 list
    // includes; kept in memory only.
    [[nodiscard]] std::optional<std::string> psnDuid(const QString& key) const;
    // Saves what pairing gave and returns the console's card key from now on.
    QString storePairing(const QString& key, const remoteplay::PairedConsole& paired,
                         const remoteplay::AccountId& accountId);

    // Starts the network search again, after a failure or a network change.
    Q_INVOKABLE void retryDiscovery();
    // Shows the card as searching for a few seconds; the search itself never
    // stops.
    Q_INVOKABLE void refresh(const QString& key);
    // Saves a console that wasn't; an empty name shows the console's own.
    Q_INVOKABLE void rename(const QString& key, const QString& name);
    Q_INVOKABLE void forget(const QString& key);
    // Plays a paired console: over the local network when it answers there. When
    // it doesn't answer within a few seconds, over its remote address if that
    // answers, else over the PSN when the PSN reaches it.
    Q_INVOKABLE void play(const QString& key);
    // Like `play`, but this PC only shows the console's screen and sends it
    // nothing: the console is played with the controllers connected to it.
    Q_INVOKABLE void playScreenOnly(const QString& key);
    // Connects to a paired console through the PSN at once. False, without
    // trying, when the console isn't paired, isn't on the account's PS5 list,
    // there is no valid PSN sign-in or no account ID is saved.
    Q_INVOKABLE bool playOverInternet(const QString& key);
    // Pairs a PS5 of the account that nothing here is paired with yet, over
    // the internet and with no PIN. The key is the card's, from the PSN list.
    Q_INVOKABLE void pairOverInternet(const QString& key);
    // Sends the wake-up packet to a paired console in rest mode; its card shows
    // it turning on until it answers ready or the wait runs out.
    Q_INVOKABLE void wake(const QString& key);
    // Stops waiting for a console being turned on.
    Q_INVOKABLE void cancelWake(const QString& key);
    // The message to show under the address field, or empty when it is valid.
    Q_INVOKABLE QString addressError(const QString& text) const;
    // Saves a console by its address and queries that address directly.
    // Returns the key of its card, which already existed for a known address.
    Q_INVOKABLE QString addByAddress(const QString& text);
    // Sets the address a saved console is reached at away from home, as typed;
    // an empty text removes it. False when the text isn't a valid address.
    Q_INVOKABLE bool setRemoteAddress(const QString& key, const QString& text);
    // The address set for playing away from home, as typed; empty when none.
    Q_INVOKABLE QString remoteAddressOf(const QString& key);

signals:
    void discoveryStatusChanged();
    void savedAccountIdChanged();
    void psnSignedInChanged();
    // A message for a toast; `tone` is info, ready, standby or danger.
    void notice(const QString& tone, const QString& title, const QString& message);

private:
    void startDiscovery();
    void setDiscoveryStatus(DiscoveryStatus status);
    // Runs on chiaki's discovery threads.
    void postHosts(std::vector<remoteplay::DiscoveredHost> hosts);
    void onHostsDiscovered(std::vector<remoteplay::DiscoveredHost> hosts);
    void logChanges(const std::vector<remoteplay::DiscoveredHost>& hosts) const;
    void refreshModel();
    void refreshPsnDevices();
    void onPsnDevicesListed(std::vector<remoteplay::PsnDevice> devices);
    [[nodiscard]] ConsoleRow rowFor(const remoteplay::ConsoleEntry& entry,
                                    const QDateTime& now) const;
    void syncManualHosts();
    void markSearching(const std::string& key);
    // Ends a search unless it was started again since `timer` was set.
    void expireSearch(const std::string& key, std::uint64_t timer);
    // Gives up on a console that didn't turn on in time.
    void expireWake(const std::string& key, std::uint64_t timer);
    // Ends the wait for the consoles that now answer ready.
    void finishWakes();
    // Remembers when the console was last played on.
    void markPlayed(const QString& key);
    // Plays on the route that the console's answer and the wait allow.
    void route(const QString& key, remoteplay::StreamRole role, bool waited);
    void playLocal(const QString& key, remoteplay::StreamRole role);
    // Shows the card as searching while the local network has its chance.
    void waitForLocal(const QString& key, remoteplay::StreamRole role);
    // Forgets a wait for the local network and the searching it showed.
    void endLocalWait(const std::string& key);
    // Gives up on the local network for a console that didn't answer in time.
    void expireLocalWait(const std::string& key, std::uint64_t timer);
    // Plays the consoles that answered while they were waited for.
    void finishLocalWaits();
    // The console's answer on the local network: from the broadcast, or from a
    // typed address other than its remote one.
    [[nodiscard]] const remoteplay::DiscoveredHost* localAnswer(const QString& key);
    [[nodiscard]] bool answersOnLan(const QString& key);
    // Whether the console's remote address answers now, as a ready console.
    [[nodiscard]] bool answersAtRemote(const QString& key);
    // Plays a paired console at its remote address, over the internet.
    void startRemote(const QString& key, remoteplay::StreamRole role);
    // The PSN route to a paired console, when it can be used now.
    [[nodiscard]] std::optional<remoteplay::PsnTarget> psnTargetFor(const QString& key);
    // False when the PSN route can't be used.
    bool startInternet(const QString& key, bool fallback, remoteplay::StreamRole role);
    // The account whose sign-in the console's PSN routes use.
    [[nodiscard]] std::optional<remoteplay::AccountId> pairedAccountOf(
        const remoteplay::SavedConsole& console) const;
    [[nodiscard]] const remoteplay::PsnDevice* findUnpairedPsn(const QString& key) const;
    // Saves a console registered over the PSN, as paired, under its MAC.
    void storeRegistration(const remoteplay::PairedConsole& paired,
                           const std::string& deviceName,
                           const remoteplay::AccountId& accountId);

    [[nodiscard]] remoteplay::SavedConsole* findSaved(const QString& key);
    [[nodiscard]] const remoteplay::DiscoveredHost* findDiscovered(const QString& key) const;
    [[nodiscard]] const remoteplay::ConsoleEntry* findEntry(const QString& key) const;
    [[nodiscard]] const remoteplay::ConsoleEntry* findEntryByAddress(
        const std::string& address) const;
    remoteplay::SavedConsole* saveDiscovered(const QString& key);
    [[nodiscard]] bool persist() const;
    void saveFile();

    ConsoleListModel model_;
    PairingController pairing_;
    StreamController& stream_;
    PsnLoginClient& psnLogin_;
    std::optional<remoteplay::ConsoleStore> store_;
    remoteplay::ConsoleFile file_;
    std::unique_ptr<remoteplay::ConsoleDiscovery> discovery_;
    std::vector<remoteplay::DiscoveredHost> discovered_;
    std::vector<remoteplay::ConsoleEntry> entries_;
    std::vector<std::string> queriedHosts_;
    PsnDevicesClient psnClient_{this};
    std::vector<remoteplay::PsnDevice> psnDevices_;
    std::vector<remoteplay::PsnMatch> psnMatches_;
    // The PS5s to pair over the internet, in the PSN's order.
    std::vector<remoteplay::PsnDevice> unpairedPsn_;
    // The consoles being searched for or turned on, with the timer that ends
    // the wait.
    std::map<std::string, std::uint64_t> searching_;
    std::map<std::string, std::uint64_t> waking_;
    // A Play press waiting for its console on the local network.
    struct LocalWait
    {
        std::uint64_t timer = 0;
        remoteplay::StreamRole role = remoteplay::StreamRole::Play;
    };
    std::map<std::string, LocalWait> localWaits_;
    std::uint64_t timerGeneration_ = 0;
    QTimer clockTimer_;
    DiscoveryStatus discoveryStatus_ = DiscoveryStatus::Unavailable;
    bool remotePlayReady_ = false;
};

} // namespace mfplay::app
