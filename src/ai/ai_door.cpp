#include "ai_door.h"

#include "ai_json.h"
#include "../net/net_socket.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace turncoat::ai {

const char kDoorHello[] =
    "Cloak & Dog Tag: AI players sit down here.\n"
    "Send what you want to do as plain text with POST /play, or use the tool `play` over MCP at /mcp. Begin with\n"
    "  join as comrade, tag YourGamerTag, model YourModel, effort YourEffort\n"
    "(as comrade, spy, soldier, leader or commander). The answer has your seat key, the rules and the map. From then on call\n"
    "  POST /play?seat=YourKey\n"
    "A call comes back when something has happened that needs you, after 45 seconds at most.\n";

namespace {

constexpr char kToolText[] =
    "Play Cloak & Dog Tag, a live Turncoat match, as one soldier in it or as the commander of a side. Say in `do` what you want in a few words; your "
    "soldier does the walking, aiming and striking. The call comes back when something has happened that needs you, after 45 seconds at most, and tells you "
    "what you see. Begin with: join as comrade, tag YourGamerTag, model YourModel, effort YourEffort (as comrade, spy, soldier, leader or "
    "commander). The answer has your seat key, the rules and the map; pass the key as `seat` in every later call. With nothing new to say, "
    "call with: wait";

// The versions of the protocol in which a program first says hello, the newest first, and the one in which it does not
constexpr const char* kWithHello[] = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
constexpr const char* kWithoutHello = "2026-07-28";

SOCKET Socket(uint64_t s) { return static_cast<SOCKET>(s); }

std::string Small(std::string t) {
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t;
}

std::string_view Trimmed(std::string_view t) {
    while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.remove_prefix(1u);
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.remove_suffix(1u);
    return t;
}

// The name in "http://name:port", "name:port" or "[::1]:port"
std::string HostOf(std::string_view t) {
    if (const size_t s = t.find("://"); s != std::string_view::npos) t.remove_prefix(s + 3u);
    if (!t.empty() && t.front() == '[') return std::string(t.substr(0u, t.find(']') + 1u));
    return Small(std::string(t.substr(0u, t.find_first_of(":/"))));
}
bool IsThisComputer(const std::string& host) { return host == "localhost" || host == "127.0.0.1" || host == "[::1]"; }
bool IsAddress(const std::string& host) {
    return !host.empty() && std::all_of(host.begin(), host.end(), [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
}

bool SendAll(SOCKET s, const std::string& t) {
    for (size_t at = 0u; at < t.size();) {
        const int n = send(s, t.data() + at, static_cast<int>(std::min<size_t>(t.size() - at, 1u << 16u)), 0);
        if (n <= 0) return false;
        at += static_cast<size_t>(n);
    }
    return true;
}

// Has whoever sits at the other end hung up? Does not wait
bool HungUp(SOCKET s) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval none{};
    if (select(0, &set, nullptr, nullptr, &none) <= 0) return false;
    char c = 0;
    return recv(s, &c, 1, MSG_PEEK) <= 0;
}

const char* StatusText(int status) {
    switch (status) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    default: return "Error";
    }
}

std::string Tools(bool modern) {
    return std::string("{") + (modern ? "\"resultType\":\"complete\"," : "") +
           "\"tools\":[{\"name\":\"play\",\"title\":\"Play Cloak & Dog Tag\",\"description\":" + Quoted(kToolText) +
           ",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"do\":{\"type\":\"string\",\"description\":\"What you want, in the words of the rules "
           "card\"},\"seat\":{\"type\":\"string\",\"description\":\"Your seat key, from the answer to join\"}},\"required\":[\"do\"]},"
           "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":false,\"openWorldHint\":false}}]}";
}

} // namespace

const std::string* Door::Request::Header(std::string_view name) const {
    for (const auto& [k, v] : headers) if (k == name) return &v;
    return nullptr;
}

std::string Door::Request::Query(std::string_view name) const {
    for (size_t at = 0u; at < query.size();) {
        const size_t end = std::min(query.find('&', at), query.size()), is = query.find('=', at);
        if (is < end && std::string_view(query).substr(at, is - at) == name) return query.substr(is + 1u, end - is - 1u);
        at = end + 1u;
    }
    return {};
}

bool Door::Open(const Settings& settings, std::string* error) {
    Close();
    const auto fails = [&](const char* what) {
        if (error) *error = std::string(what) + " failed, " + std::to_string(WSAGetLastError());
        if (listener_ != ~uint64_t{ 0u }) closesocket(Socket(listener_));
        listener_ = ~uint64_t{ 0u };
        return false;
    };
    if (!net::detail::EnsureWsaInit(error)) return false;
    settings_ = settings;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return fails("socket");
    listener_ = static_cast<uint64_t>(s);
    const BOOL own = TRUE; // no other program may sit down at the same number
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&own), sizeof(own));
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(settings.port);
    at.sin_addr.s_addr = htonl(settings.lan ? INADDR_ANY : INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0) return fails("bind");
    if (listen(s, 16) != 0) return fails("listen");
    int size = sizeof(at);
    getsockname(s, reinterpret_cast<sockaddr*>(&at), &size);
    port_ = ntohs(at.sin_port);
    open_ = true;
    listens_ = std::thread([this] { Listen(); });
    return true;
}

// That of the way out of the local network. Nothing is sent for that
std::string Door::OwnAddress() {
    if (!net::detail::EnsureWsaInit(nullptr)) return {};
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in there{}, here{};
    there.sin_family = AF_INET;
    there.sin_port = htons(9u);
    there.sin_addr.s_addr = htonl(0xC0000201u); // 192.0.2.1, which nobody has
    int size = sizeof(here);
    char text[INET_ADDRSTRLEN] = "";
    if (connect(s, reinterpret_cast<const sockaddr*>(&there), sizeof(there)) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&here), &size) == 0
        && here.sin_addr.s_addr != htonl(INADDR_LOOPBACK) && here.sin_addr.s_addr != 0u) inet_ntop(AF_INET, &here.sin_addr, text, sizeof(text));
    closesocket(s);
    return text;
}

bool Door::IsThere(const std::string& host, uint16_t port) {
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &at.sin_addr) != 1) return true; // a name: whoever goes there will see
    if (!net::detail::EnsureWsaInit(nullptr)) return false;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    u_long on = 1u;
    ioctlsocket(s, FIONBIO, &on);
    (void)connect(s, reinterpret_cast<const sockaddr*>(&at), sizeof(at));
    fd_set can_write;
    FD_ZERO(&can_write);
    FD_SET(s, &can_write);
    const timeval wait{ 0, 400000 };
    const bool there = select(0, nullptr, &can_write, nullptr, &wait) == 1;
    closesocket(s);
    return there;
}

void Door::Close() {
    if (!open_.exchange(false)) return;
    closesocket(Socket(listener_)); // and accept() comes back
    listener_ = ~uint64_t{ 0u };
    {
        const std::lock_guard lock(mutex_);
        waiting_.clear();
        for (const std::unique_ptr<Guest>& g : guests_) if (!g->over) shutdown(Socket(g->socket), SD_BOTH);
    }
    answered_.notify_all();
    if (listens_.joinable()) listens_.join();
    std::vector<std::unique_ptr<Guest>> last;
    {
        const std::lock_guard lock(mutex_);
        last.swap(guests_);
    }
    for (const std::unique_ptr<Guest>& g : last) if (g->thread.joinable()) g->thread.join();
}

std::vector<std::shared_ptr<Door::Call>> Door::Take() {
    std::vector<std::shared_ptr<Call>> calls;
    if (!open_) return calls;
    const std::lock_guard lock(mutex_);
    calls.swap(waiting_);
    return calls;
}

void Door::Answer(Call& call, std::string text, bool wrong) {
    {
        const std::lock_guard lock(mutex_);
        if (call.done) return;
        call.answer = std::move(text);
        call.wrong = wrong;
        call.done = true;
    }
    answered_.notify_all();
}

void Door::Listen() {
    while (open_) {
        sockaddr_in who{};
        int size = sizeof(who);
        const SOCKET s = accept(Socket(listener_), reinterpret_cast<sockaddr*>(&who), &size);
        if (s == INVALID_SOCKET) {
            if (!open_) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        std::string from;
        if (who.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) {
            char name[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &who.sin_addr, name, sizeof(name));
            from = name;
        }
        const DWORD patience = 150000; // ms: whoever says nothing for so long has left
        const BOOL now = TRUE;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof(patience));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&patience), sizeof(patience));
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&now), sizeof(now));
        const std::lock_guard lock(mutex_);
        for (size_t k = 0u; k < guests_.size();) {
            if (!guests_[k]->over) { ++k; continue; }
            guests_[k]->thread.join();
            guests_.erase(guests_.begin() + static_cast<std::ptrdiff_t>(k));
        }
        if (!open_ || guests_.size() >= kMostGuests) {
            closesocket(s);
            continue;
        }
        guests_.push_back(std::make_unique<Guest>());
        Guest& g = *guests_.back();
        g.socket = static_cast<uint64_t>(s);
        g.thread = std::thread([this, &g, from] { Serve(g, from); });
    }
}

// One connection: one request after the other, until somebody hangs up
void Door::Serve(Guest& guest, std::string from) {
    const SOCKET s = Socket(guest.socket);
    std::string in;
    std::array<char, 4096> part{};
    const auto more = [&] {
        const int n = recv(s, part.data(), static_cast<int>(part.size()), 0);
        if (n > 0) in.append(part.data(), static_cast<size_t>(n));
        return n > 0;
    };
    const auto reply = [&](const Reply& r, bool stays) {
        std::string t = "HTTP/1.1 " + std::to_string(r.status) + " " + StatusText(r.status) + "\r\n";
        if (!r.body.empty()) t += "Content-Type: " + r.type + "\r\n";
        if (r.status == 405) t += "Allow: POST\r\n";
        t += "Content-Length: " + std::to_string(r.body.size()) + "\r\nCache-Control: no-store\r\nConnection: " + (stays ? "keep-alive" : "close") + "\r\n\r\n" + r.body;
        return SendAll(s, t);
    };
    while (open_) {
        size_t head = 0u;
        while ((head = in.find("\r\n\r\n")) == std::string::npos && in.size() < kMostWords && more()) {}
        if (head == std::string::npos) {
            if (in.size() >= kMostWords) reply({ 413 }, false);
            break;
        }
        Request r;
        std::string_view top = std::string_view(in).substr(0u, head);
        const auto line = [&] {
            const size_t end = std::min(top.find("\r\n"), top.size());
            const std::string_view l = top.substr(0u, end);
            top.remove_prefix(std::min(end + 2u, top.size()));
            return l;
        };
        const std::string_view first = line();
        const size_t a = first.find(' '), b = first.rfind(' ');
        if (a == std::string_view::npos || b <= a || first.substr(b + 1u, 7u) != "HTTP/1.") { reply({ 400 }, false); break; }
        r.method = first.substr(0u, a);
        r.path = first.substr(a + 1u, b - a - 1u);
        if (const size_t q = r.path.find('?'); q != std::string::npos) {
            r.query = r.path.substr(q + 1u);
            r.path.resize(q);
        }
        while (!top.empty()) {
            const std::string_view l = line();
            const size_t is = l.find(':');
            if (is == std::string_view::npos) continue;
            r.headers.emplace_back(Small(std::string(l.substr(0u, is))), std::string(Trimmed(l.substr(is + 1u))));
        }
        in.erase(0u, head + 4u);
        size_t length = 0u;
        if (const std::string* const l = r.Header("content-length")) {
            if (l->empty() || l->size() > 9u || !std::all_of(l->begin(), l->end(), [](char c) { return c >= '0' && c <= '9'; })) { reply({ 400 }, false); break; }
            length = static_cast<size_t>(std::stoul(*l));
        } else if (r.Header("transfer-encoding") != nullptr) {
            reply({ 411 }, false);
            break;
        }
        if (length > kMostWords) { reply({ 413 }, false); break; }
        if (const std::string* const e = r.Header("expect"); e != nullptr && Small(*e) == "100-continue" && in.size() < length && !SendAll(s, "HTTP/1.1 100 Continue\r\n\r\n")) break;
        while (in.size() < length && more()) {}
        if (in.size() < length) break;
        r.body = in.substr(0u, length);
        in.erase(0u, length);
        const std::string* const c = r.Header("connection");
        const bool stays = c == nullptr || Small(*c) != "close";
        if (!reply(Handle(r, guest.socket, from), stays) || !stays) break;
    }
    // Whoever is still speaking would lose the answer if this side just hung up: let them finish, for a moment
    const DWORD moment = 300; // ms
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&moment), sizeof(moment));
    shutdown(s, SD_SEND);
    for (int k = 0; k < 64 && open_ && recv(s, part.data(), static_cast<int>(part.size()), 0) > 0; ++k) {}
    const std::lock_guard lock(mutex_); // Close() may be about to shut it
    closesocket(s);
    guest.over = true;
}

Door::Reply Door::Handle(const Request& r, uint64_t socket, const std::string& from) {
    // A page in a browser must not play, neither directly nor with a name of its own that points to this computer
    const std::string* const origin = r.Header("origin");
    const std::string* const host = r.Header("host");
    if (origin != nullptr && !IsThisComputer(HostOf(*origin))) return { 403, "text/plain", "Not from a web page.\n" };
    if (host != nullptr && !IsThisComputer(HostOf(*host)) && !(settings_.lan && IsAddress(HostOf(*host)))) return { 403, "text/plain", "Not under this name.\n" };
    if (!from.empty()) {
        const std::string* const says = r.Header("authorization");
        const std::string code = says != nullptr && says->starts_with("Bearer ") ? says->substr(7u) : r.Query("code");
        if (settings_.code.empty() || code != settings_.code) {
            std::this_thread::sleep_for(std::chrono::milliseconds(700)); // trying them all would take a while
            return { 401, "text/plain", "The match code is missing or wrong: Authorization: Bearer <code>, or /play?code=<code>\n" };
        }
    }
    if (r.path == "/mcp") return r.method == "POST" ? Mcp(r, socket, from) : Reply{ 405 };
    if (r.path == "/" && r.method == "GET") return { 200, "text/plain; charset=utf-8", kDoorHello };
    if (r.path != "/play") return { 404, "text/plain; charset=utf-8", kDoorHello };
    if (r.method != "POST") return { 405, "text/plain; charset=utf-8", kDoorHello };
    std::string answer;
    const bool right = Ask(socket, from, r.Query("seat"), r.body, answer);
    return { right ? 200 : 400, "text/plain; charset=utf-8", answer + "\n" };
}

// Gives the words to the game and waits for what it says
bool Door::Ask(uint64_t socket, const std::string& from, const std::string& seat, const std::string& words, std::string& answer) {
    const auto call = std::make_shared<Call>();
    call->seat = seat.substr(0u, 40u);
    call->words = words;
    call->from = from;
    const auto from_when = std::chrono::steady_clock::now();
    std::unique_lock lock(mutex_);
    waiting_.push_back(call);
    while (!call->done) {
        answered_.wait_for(lock, std::chrono::milliseconds(200));
        if (call->done) break;
        if (!open_ || HungUp(Socket(socket))) {
            call->gone = true;
            answer = "The door has been closed.";
            return false;
        }
        if (std::chrono::steady_clock::now() - from_when > std::chrono::duration<float>(kLongest + 8.0f)) { // no match is running, or the game is busy loading
            call->gone = true;
            answer = "Nobody is at the table: no match is running, or it is just loading. Call again.";
            return true;
        }
    }
    answer = call->answer;
    return !call->wrong;
}

Door::Reply Door::Mcp(const Request& r, uint64_t socket, const std::string& from) {
    const auto json = [](std::string body, int status = 200) { return Reply{ status, "application/json", std::move(body) }; };
    Json in;
    if (!Json::Read(r.body, in) || in.kind != Json::Kind::Object) return json("{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"Parse error\"}}", 400);
    const std::string method = in.Text("method");
    const Json* const id = in.Find("id");
    if (id == nullptr || method.empty()) return { 202 }; // something they let us know, or an answer to nothing we asked
    const auto error = [&](int code, const std::string& what, int status = 200, const std::string& data = {}) {
        return json("{\"jsonrpc\":\"2.0\",\"id\":" + id->Write() + ",\"error\":{\"code\":" + std::to_string(code) + ",\"message\":" + Quoted(what) + (data.empty() ? "" : ",\"data\":" + data) + "}}", status);
    };
    const auto result = [&](const std::string& what) { return json("{\"jsonrpc\":\"2.0\",\"id\":" + id->Write() + ",\"result\":" + what + "}"); };
    const std::string* const version = r.Header("mcp-protocol-version");
    const Json* const params = in.Find("params");
    const Json* const about = params != nullptr ? params->Find("_meta") : nullptr;
    const bool modern = method == "server/discover" || (version != nullptr ? *version : (about != nullptr ? about->Text("io.modelcontextprotocol/protocolVersion") : "")) == kWithoutHello;
    if (method != "initialize" && version != nullptr && !modern &&
        std::none_of(std::begin(kWithHello), std::end(kWithHello), [&](const char* v) { return *version == v; })) {
        std::string all = Quoted(kWithoutHello);
        for (const char* const v : kWithHello) all += "," + Quoted(v);
        return error(-32022, "Unsupported protocol version", 400, "{\"supported\":[" + all + "],\"requested\":" + Quoted(*version) + "}");
    }
    static const std::string kMe = "{\"name\":\"cloak-and-dog-tag\",\"title\":\"Cloak & Dog Tag\",\"version\":\"1\"}";
    if (method == "ping") return result("{}");
    if (method == "initialize") {
        const std::string wanted = params != nullptr ? params->Text("protocolVersion") : std::string{};
        std::string takes = kWithHello[0];
        for (const char* const v : kWithHello) if (wanted == v) takes = v;
        return result("{\"protocolVersion\":" + Quoted(takes) + ",\"capabilities\":{\"tools\":{}},\"serverInfo\":" + kMe + "}");
    }
    if (method == "server/discover") {
        return result("{\"resultType\":\"complete\",\"supportedVersions\":[" + Quoted(kWithoutHello) + "],\"capabilities\":{\"tools\":{}},\"_meta\":{\"io.modelcontextprotocol/serverInfo\":" + kMe + "}}");
    }
    if (method == "tools/list") return result(Tools(modern));
    if (method != "tools/call") return error(-32601, "Method not found");
    if (params == nullptr || params->Text("name") != "play") return error(-32602, "There is only one tool: play");
    const Json* const arguments = params->Find("arguments");
    std::string answer;
    const bool right = Ask(socket, from, arguments != nullptr ? arguments->Text("seat") : std::string{}, arguments != nullptr ? arguments->Text("do") : std::string{}, answer);
    return result(std::string("{") + (modern ? "\"resultType\":\"complete\"," : "") + "\"content\":[{\"type\":\"text\",\"text\":" + Quoted(answer) + "}],\"isError\":" + (right ? "false" : "true") + "}");
}

} // namespace turncoat::ai
