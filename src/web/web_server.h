#pragma once

#include "core/live_store.h"

#include <memory>
#include <string>
#include <thread>

namespace ds {

/// The session that is on the screen now, shared between the window and the web server.
class CurrentStore {
public:
    void set(std::shared_ptr<const LiveStore> store) {
        const std::scoped_lock lock(m_mutex);
        m_store = std::move(store);
    }
    [[nodiscard]] std::shared_ptr<const LiveStore> get() const {
        const std::scoped_lock lock(m_mutex);
        return m_store;
    }

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<const LiveStore> m_store;
};

struct WebOptions {
    /// 0 takes any free port; see WebServer::port().
    int port = 8080;
    /// False: only programs on this computer can connect. True: everybody in the local network
    /// who knows the access code.
    bool localNetwork = false;
    /// Needed when `localNetwork` is on.
    std::string accessCode{};
};

/// A small read-only page with the current values and a graph, for a phone or a second screen.
///
/// The server has its own threads and only reads the store. Every viewer gets the newest state
/// twice a second; a slow viewer simply gets it less often and holds nobody else. There is no
/// request that changes anything.
class WebServer {
public:
    static constexpr int kMostViewers = 8;
    static constexpr std::chrono::milliseconds kPeriod{500};
    /// Wrong codes in a minute before the server stops listening to more of them.
    static constexpr int kWrongCodes = 5;

    explicit WebServer(std::shared_ptr<const CurrentStore> current);
    /// Stops and waits for the threads: about three seconds at most when a viewer hangs.
    ~WebServer();
    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;
    WebServer(WebServer&&) = delete;
    WebServer& operator=(WebServer&&) = delete;

    /// Returns an empty message, or the reason why it did not start.
    [[nodiscard]] Message start(const WebOptions& options);
    /// Returns at once; the threads end in the background.
    void stop();
    [[nodiscard]] bool running() const;
    [[nodiscard]] int port() const;
    [[nodiscard]] int viewers() const;

    /// Eight characters that are hard to mix up, from the random source of the system.
    [[nodiscard]] static std::string makeAccessCode();

private:
    class Running;

    std::shared_ptr<const CurrentStore> m_current;
    std::shared_ptr<Running> m_running;
    std::vector<std::thread> m_ending;
};

/// Whether an IPv4 address belongs to this computer or to a private network. Exposed for the tests.
[[nodiscard]] bool isLocalAddress(std::string_view address);

/// The state of a session as the page gets it. `graphField` is the field whose last minute is
/// included. Exposed for the tests.
[[nodiscard]] std::string stateJson(const LiveStore* store, std::size_t graphField);

} // namespace ds
