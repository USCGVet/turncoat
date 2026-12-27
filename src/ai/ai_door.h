#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace turncoat::ai {

struct Json;

// The door AI players come in through: a small HTTP server inside the game or the server program. There are two ways to say the
// same words. POST /play takes them as plain text, with the seat in the address (/play?seat=...), and answers in plain text. POST /mcp
// speaks the Model Context Protocol, with one tool called play, for Claude Code and other programs that know it. Whoever calls gets
// no answer until the game has one, so the game decides when somebody has to think.
// Only this computer can reach it, unless `lan` is set; from another one the match code is needed.
class Door {
public:
    struct Settings {
        uint16_t port = 27970u;         // 0: any that is free
        bool lan = false;
        std::string code;               // for calls from other computers
    };
    struct Call {
        std::string seat, words, from;  // from: the address, empty for this computer
        std::atomic<bool> gone{ false }; // nobody listens any more
    private:
        friend class Door;
        std::string answer;
        bool wrong = false, done = false;
    };

    Door() = default;
    ~Door() { Close(); }
    Door(const Door&) = delete;
    Door& operator=(const Door&) = delete;

    bool Open(const Settings& settings, std::string* error = nullptr);
    void Close();
    bool IsOpen() const { return open_.load(); }
    uint16_t Port() const { return port_; }
    bool Lan() const { return settings_.lan; }
    static std::string OwnAddress();                                // of this computer in the local network, empty = none
    static bool IsThere(const std::string& host, uint16_t port);    // whether anybody listens at that address. Takes 0.4 s at most

    std::vector<std::shared_ptr<Call>> Take();                      // those that have come in since the last time
    void Answer(Call& call, std::string text, bool wrong = false);

    static constexpr uint32_t kMostGuests = 48u;                    // connections at a time
    static constexpr uint32_t kMostWords = 16u * 1024u;             // bytes of one request
    static constexpr float kLongest = 45.0f;                        // s the game may take to answer: many programs give up after 60

private:
    struct Request {
        std::string method, path, query, body;
        std::vector<std::pair<std::string, std::string>> headers;   // names in small letters
        const std::string* Header(std::string_view name) const;
        std::string Query(std::string_view name) const;
    };
    struct Reply {
        int status = 200;
        std::string type = "text/plain; charset=utf-8", body;
    };
    struct Guest {
        std::thread thread;
        uint64_t socket = ~uint64_t{ 0u };
        std::atomic<bool> over{ false };
    };

    void Listen();
    void Serve(Guest& guest, std::string from);
    Reply Handle(const Request& r, uint64_t socket, const std::string& from);
    Reply Mcp(const Request& r, uint64_t socket, const std::string& from);
    bool Ask(uint64_t socket, const std::string& from, const std::string& seat, const std::string& words, std::string& answer); // false: went wrong

    Settings settings_{};
    std::atomic<bool> open_{ false };
    uint16_t port_ = 0u;
    uint64_t listener_ = ~uint64_t{ 0u };
    std::thread listens_;
    std::mutex mutex_;                                              // of everything below, and of what a call says
    std::condition_variable answered_;
    std::vector<std::shared_ptr<Call>> waiting_;                    // for the game to take them
    std::vector<std::unique_ptr<Guest>> guests_;
};

extern const char kDoorHello[];                                     // what somebody reads who knocks without knowing how

} // namespace turncoat::ai
