#include "web/web_server.h"

#include "web/web_page.h"

// Limits that make sense for a page on a phone, not for a public server.
#define CPPHTTPLIB_FORM_URL_ENCODED_PAYLOAD_MAX_LENGTH 256
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <deque>
#include <random>

namespace ds {

namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kCookie = "devicescope";
constexpr auto kGraphTime = std::chrono::seconds(60);
constexpr std::size_t kGraphPoints = 180;
constexpr auto kWriteTimeout = std::chrono::seconds(2);
constexpr std::size_t kThreads = 4;

/// 16 random bytes as hex.
std::string randomToken() {
    std::random_device random;
    Bytes bytes;
    for (int i = 0; i < 4; ++i) {
        appendUnsigned(bytes, random(), 4, ByteOrder::Big);
    }
    std::string text = toHex(bytes);
    std::erase(text, ' ');
    return text;
}

/// Compares in a time that does not depend on the place of the first difference.
bool sameSecret(std::string_view given, std::string_view expected) {
    if (given.size() != expected.size()) {
        return false;
    }
    int difference = 0;
    for (std::size_t i = 0; i < given.size(); ++i) {
        difference |=
            static_cast<unsigned char>(given[i]) ^ static_cast<unsigned char>(expected[i]);
    }
    return difference == 0;
}

std::string cookieOf(const httplib::Request& request) {
    const std::string header = request.get_header_value("Cookie");
    const std::string name = std::string(kCookie) + "=";
    std::size_t at = 0;
    while (at < header.size()) {
        const std::size_t end = std::min(header.find(';', at), header.size());
        std::string_view part = std::string_view(header).substr(at, end - at);
        while (part.starts_with(' ')) {
            part.remove_prefix(1);
        }
        if (part.starts_with(name)) {
            return std::string(part.substr(name.size()));
        }
        at = end + 1;
    }
    return {};
}

/// "http://192.168.1.5:8080" -> "192.168.1.5:8080"
std::string_view hostOfOrigin(std::string_view origin) {
    const std::size_t at = origin.find("://");
    return at == std::string_view::npos ? std::string_view() : origin.substr(at + 3);
}

nlohmann::json valueJson(double value) {
    return std::isfinite(value) ? nlohmann::json(value) : nlohmann::json(nullptr);
}

const char* stateName(LinkState state) {
    switch (state) {
    case LinkState::Stopped:
        return "stopped";
    case LinkState::Connecting:
        return "connecting";
    case LinkState::Connected:
        return "connected";
    case LinkState::Silent:
        return "silent";
    case LinkState::Waiting:
        return "waiting";
    case LinkState::Ended:
        return "ended";
    }
    return "";
}

} // namespace

bool isLocalAddress(std::string_view address) {
    std::array<unsigned, 4> parts{};
    const char* at = address.data();
    const char* const end = at + address.size();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto [next, error] = std::from_chars(at, end, parts.at(i));
        const bool last = i + 1 == parts.size();
        if (error != std::errc() || parts.at(i) > 255 ||
            (last ? next != end : next == end || *next != '.')) {
            return false;
        }
        at = last ? next : next + 1;
    }
    const auto [a, b, c, d] = parts;
    return a == 127 || a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31) ||
           (a == 169 && b == 254);
}

std::string stateJson(const LiveStore* store, std::size_t graphField) {
    nlohmann::json root;
    if (store == nullptr) {
        root["state"] = "stopped";
        root["fields"] = nlohmann::json::array();
        return root.dump();
    }
    const PacketFormat& format = store->format();
    const LiveStatus status = store->status();
    root["state"] = stateName(status.state);
    root["device"] = {{"en", format.name}, {"uk", format.nameUk}};
    root["good"] = status.counters.good;
    root["broken"] = status.counters.broken;
    // Without a packet number in the packets nobody can know it, and "0" would be a false promise.
    root["lost"] =
        format.sequenceIndex() ? nlohmann::json(status.counters.lost) : nlohmann::json(nullptr);
    root["rate"] = std::round(status.packetsPerSecond * 10) / 10;
    nlohmann::json fields = nlohmann::json::array();
    for (std::size_t i = 0; i < format.fields.size(); ++i) {
        const Field& field = format.fields[i];
        const FieldState& now = status.fields[i];
        nlohmann::json item{{"en", field.label},
                            {"uk", field.labelUk},
                            {"unit", {{"en", field.unit}, {"uk", field.unitUk}}},
                            {"decimals", field.decimals},
                            {"value", now.known ? valueJson(now.value) : nlohmann::json(nullptr)},
                            {"limit", now.limit == LimitState::Above   ? 1
                                      : now.limit == LimitState::Below ? -1
                                                                       : 0}};
        if (isYesNo(field)) {
            item["bool"] = true;
        }
        if (field.role == FieldRole::Sequence) {
            item["number"] = true;
        }
        fields.push_back(std::move(item));
    }
    root["fields"] = std::move(fields);
    if (graphField >= format.fields.size()) {
        // The viewer chose the field of another device. Better the first value than nothing.
        const auto first = std::ranges::find(format.fields, FieldRole::Value, &Field::role);
        graphField = first != format.fields.end()
                         ? static_cast<std::size_t>(first - format.fields.begin())
                         : 0;
    }
    if (graphField < format.fields.size()) {
        const Micros right = store->now();
        nlohmann::json points = nlohmann::json::array();
        for (const HistoryPoint& point :
             store->history(graphField, right - kGraphTime, right, kGraphPoints)) {
            // Seconds before now, the lowest and the highest value.
            const double ago = std::chrono::duration<double>(right - point.at).count();
            points.push_back(
                {std::round(ago * 100) / 100, valueJson(point.low), valueJson(point.high)});
        }
        root["graph"] = {{"field", graphField}, {"points", std::move(points)}};
    }
    // Names come from a file of the user; a wrong byte in them must not break the answer.
    return root.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

/// Everything that lives from start() to the end of the last thread.
class WebServer::Running {
public:
    Running(std::shared_ptr<const CurrentStore> current, WebOptions options)
        : m_current(std::move(current)), m_options(std::move(options)) {
        setLimits();
        setRoutes();
    }

    [[nodiscard]] bool bind() {
        const std::string address = m_options.localNetwork ? "0.0.0.0" : "127.0.0.1";
        if (m_options.port == 0) {
            m_port = m_server.bind_to_any_port(address);
        } else {
            m_port = m_server.bind_to_port(address, m_options.port) ? m_options.port : -1;
        }
        return m_port > 0;
    }
    void listen() {
        m_thread = std::thread([this] { m_server.listen_after_bind(); });
        m_server.wait_until_ready();
    }
    void requestStop() { m_server.stop(); }
    void join() { m_thread.join(); }

    [[nodiscard]] int port() const { return m_port; }
    [[nodiscard]] int viewers() const { return m_viewers; }

private:
    void setLimits();
    void setRoutes();
    [[nodiscard]] bool hostIsOurs(const httplib::Request& request) const;
    [[nodiscard]] bool allowed(const httplib::Request& request) const;
    [[nodiscard]] httplib::Server::HandlerResponse check(const httplib::Request& request,
                                                         httplib::Response& response) const;
    void login(const httplib::Request& request, httplib::Response& response);
    void serveViewer(httplib::ws::WebSocket& socket);

    std::shared_ptr<const CurrentStore> m_current;
    const WebOptions m_options;
    /// What the browser keeps after a correct code. It is new at every start of the server.
    const std::string m_token = randomToken();
    httplib::Server m_server;
    std::thread m_thread;
    int m_port = -1;
    std::atomic<int> m_viewers = 0;
    std::mutex m_wrongMutex;
    std::deque<Clock::time_point> m_wrong;
};

void WebServer::Running::setLimits() {
    m_server.new_task_queue = [] {
        // The library deletes it. NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        return new httplib::ThreadPool(kThreads, kThreads + kMostViewers, 32);
    };
    m_server.set_socket_options([](socket_t socket) {
#ifdef _WIN32
        // On Windows "reuse address" would let two programs take the same port.
        httplib::set_socket_opt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
        httplib::set_socket_opt(socket, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
    });
    m_server.set_read_timeout(std::chrono::seconds(5));
    m_server.set_write_timeout(kWriteTimeout);
    m_server.set_keep_alive_max_count(20);
    m_server.set_keep_alive_timeout(2);
    m_server.set_payload_max_length(256);
    m_server.set_websocket_max_message_length(64);
    m_server.set_websocket_ping_interval(5);
    m_server.set_websocket_max_missed_pongs(3);
    m_server.set_default_headers({
        {"Content-Security-Policy",
         "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; "
         "img-src data:; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"},
        {"X-Content-Type-Options", "nosniff"},
        {"Referrer-Policy", "no-referrer"},
        {"Cache-Control", "no-store"},
    });
}

/// A web site from outside can point its own name to our address and then read us through the
/// browser of the user. Such requests carry the name of that site, so names are not accepted.
bool WebServer::Running::hostIsOurs(const httplib::Request& request) const {
    const std::string host = request.get_header_value("Host");
    const std::string port = ":" + std::to_string(m_port);
    for (const char* const name : {"127.0.0.1", "localhost"}) {
        if (host == name + port || (m_port == 80 && host == name)) {
            return true;
        }
    }
    if (!m_options.localNetwork) {
        return false;
    }
    const std::string address = host.substr(0, host.find(':'));
    return !address.empty() && address.find_first_not_of("0123456789.") == std::string::npos;
}

bool WebServer::Running::allowed(const httplib::Request& request) const {
    return !m_options.localNetwork || sameSecret(cookieOf(request), m_token);
}

httplib::Server::HandlerResponse WebServer::Running::check(const httplib::Request& request,
                                                           httplib::Response& response) const {
    using Answer = httplib::Server::HandlerResponse;
    // The port is open on every network of the computer, and one of them may be the internet.
    if (!isLocalAddress(request.remote_addr)) {
        response.status = httplib::StatusCode::Forbidden_403;
        return Answer::Handled;
    }
    if (!hostIsOurs(request)) {
        response.status = httplib::StatusCode::MisdirectedRequest_421;
        return Answer::Handled;
    }
    if (request.path == "/ws") {
        // Browsers send cookies also with sockets that a strange page opens.
        if (request.has_header("Origin") &&
            hostOfOrigin(request.get_header_value("Origin")) != request.get_header_value("Host")) {
            response.status = httplib::StatusCode::Forbidden_403;
            return Answer::Handled;
        }
        if (!allowed(request)) {
            response.status = httplib::StatusCode::Unauthorized_401;
            return Answer::Handled;
        }
        // Every viewer takes a thread for the whole time.
        if (m_viewers >= kMostViewers) {
            response.status = httplib::StatusCode::ServiceUnavailable_503;
            return Answer::Handled;
        }
    }
    return Answer::Unhandled;
}

void WebServer::Running::setRoutes() {
    m_server.set_pre_request_handler(
        [this](const httplib::Request& request, httplib::Response& response) {
            return check(request, response);
        });
    const auto page = [this](const char* path, std::string_view text, const char* type) {
        m_server.Get(path, [text, type](const httplib::Request&, httplib::Response& response) {
            response.set_content(text.data(), text.size(), type);
        });
    };
    page("/", kPageHtml, "text/html; charset=utf-8");
    page("/page.js", kPageJs, "text/javascript; charset=utf-8");
    page("/page.css", kPageCss, "text/css; charset=utf-8");
    // Tells the page whether to ask for the code.
    m_server.Get("/session", [this](const httplib::Request& request, httplib::Response& response) {
        const nlohmann::json answer{{"allowed", allowed(request)},
                                    {"full", m_viewers >= kMostViewers}};
        response.set_content(answer.dump(), "application/json");
    });
    m_server.Post("/login", [this](const httplib::Request& request, httplib::Response& response) {
        login(request, response);
    });
    m_server.WebSocket("/ws", [this](const httplib::Request&, httplib::ws::WebSocket& socket) {
        // Two viewers may pass the first check at the same time.
        if (++m_viewers <= kMostViewers) {
            serveViewer(socket);
        }
        --m_viewers;
    });
}

void WebServer::Running::login(const httplib::Request& request, httplib::Response& response) {
    {
        // The limit is common for everybody: in a local network an address is easy to change.
        const std::scoped_lock lock(m_wrongMutex);
        const Clock::time_point now = Clock::now();
        while (!m_wrong.empty() && now - m_wrong.front() > std::chrono::minutes(1)) {
            m_wrong.pop_front();
        }
        if (m_wrong.size() >= static_cast<std::size_t>(kWrongCodes)) {
            response.status = httplib::StatusCode::TooManyRequests_429;
            return;
        }
        if (!m_options.localNetwork || !sameSecret(request.body, m_options.accessCode)) {
            m_wrong.push_back(now);
            response.status = httplib::StatusCode::Forbidden_403;
            return;
        }
    }
    response.set_header("Set-Cookie", std::string(kCookie) + "=" + m_token +
                                          "; HttpOnly; SameSite=Strict; Path=/");
    response.status = httplib::StatusCode::NoContent_204;
}

/// Sends the newest state again and again until the viewer leaves. Nothing is queued: if the
/// viewer is slow, the states in between are never made.
void WebServer::Running::serveViewer(httplib::ws::WebSocket& socket) {
    std::size_t graphField = 1;
    Clock::time_point next = Clock::now();
    for (;;) {
        const std::shared_ptr<const LiveStore> store = m_current->get();
        if (!socket.send(stateJson(store.get(), graphField))) {
            return;
        }
        next = std::max(next + kPeriod, Clock::now());
        while (Clock::now() < next) {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now());
            socket.set_read_timeout(std::max(left, std::chrono::milliseconds(1)));
            std::string message;
            const httplib::ws::ReadResult result = socket.read(message);
            if (result == httplib::ws::Fail) {
                return;
            }
            // The only thing a viewer can say is which field to draw.
            if (result == httplib::ws::Text && message.starts_with("graph ")) {
                const char* const end = message.data() + message.size();
                std::size_t field = 0;
                if (std::from_chars(message.data() + 6, end, field).ptr == end) {
                    graphField = field;
                }
            }
        }
    }
}

WebServer::WebServer(std::shared_ptr<const CurrentStore> current) : m_current(std::move(current)) {}

WebServer::~WebServer() {
    stop();
    for (std::thread& thread : m_ending) {
        thread.join();
    }
}

Message WebServer::start(const WebOptions& options) {
    stop();
    if (options.localNetwork && options.accessCode.size() < 8) {
        return Message(QT_TRANSLATE_NOOP("Web", "The access code needs 8 characters or more"));
    }
    auto running = std::make_shared<Running>(m_current, options);
    if (!running->bind()) {
        return Message(QT_TRANSLATE_NOOP("Web", "Port %1 is taken by another program"),
                       {std::to_string(options.port)});
    }
    running->listen();
    m_running = std::move(running);
    return {};
}

void WebServer::stop() {
    if (!m_running) {
        return;
    }
    m_running->requestStop();
    // A viewer that hangs holds its thread until the write timeout; the window does not wait.
    m_ending.emplace_back([running = std::exchange(m_running, nullptr)] { running->join(); });
}

bool WebServer::running() const {
    return m_running != nullptr;
}

int WebServer::port() const {
    return m_running ? m_running->port() : 0;
}

int WebServer::viewers() const {
    return m_running ? m_running->viewers() : 0;
}

std::string WebServer::makeAccessCode() {
    // Without 0 and O, 1 and I and L. 31 letters give almost 40 bits, and five attempts a minute.
    static constexpr std::string_view kLetters = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
    std::random_device random;
    std::uniform_int_distribution<std::size_t> pick(0, kLetters.size() - 1);
    std::string code;
    for (int i = 0; i < 8; ++i) {
        code += kLetters[pick(random)];
    }
    return code;
}

} // namespace ds
