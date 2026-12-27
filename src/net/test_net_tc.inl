// TC maps: what a joined player gets for their HUD, and what happens to packets that are cut, mixed up or made up. Part of test_net.cpp.

#include "net_tc_join.h"
#include "net_tc_letters.h"

#include "../core/tc_rules.h"

#include <atomic>
#include <random>

namespace {

// Fills every field with something it may be, the ends of its range more often than anything else
struct HudFiller {
    static constexpr bool kReads = false;
    std::mt19937_64& rng;

    uint64_t Pick(uint64_t most) {
        switch (rng() % 8u) {
        case 0: return 0u;
        case 1: return most;
        default: return most == UINT64_MAX ? rng() : rng() % (most + 1u);
        }
    }
    void Flag(bool& b) { b = (rng() & 1u) != 0u; }
    template <class T> void Whole(T& v, int64_t least, int64_t most) { v = static_cast<T>(least + static_cast<int64_t>(Pick(static_cast<uint64_t>(most - least)))); }
    template <class E> void Kind(E& e, uint32_t count) { e = static_cast<E>(Pick(count - 1u)); }
    void Real(float& v, float least, float step, uint32_t bits) { v = least + static_cast<float>(Pick((1ull << bits) - 1u)) * step; }
    void Exact(float& v, float least, float most) { v = clamp_val(least + (most - least) * static_cast<float>(Pick(1000u)) / 1000.0f, least, most); }
    void Share(float& v) { Real(v, 0.0f, 1.0f / 255.0f, 8u); }
    void Maybe(float& v, float step, uint32_t bits) {
        v = -1.0f;
        if ((rng() & 1u) != 0u) Real(v, 0.0f, step, bits);
    }
    void Turn(float& rad) { rad = static_cast<float>(Pick(65534u)) * (kTwoPi / 65535.0f); }
    void Place(Vec3& p) { for (float* f : { &p.x, &p.y, &p.z }) Real(*f, -2048.0f, 1.0f / 16.0f, 16u); }
    template <size_t N> void Text(char (&s)[N]) {
        std::memset(s, 0, N);
        const size_t n = static_cast<size_t>(Pick(N - 1u));
        for (size_t i = 0u; i < n; ++i) s[i] = static_cast<char>(0x20u + rng() % 0x5Fu);
    }
    template <class V, class F> void List(std::vector<V>& v, uint32_t most, F&& each) {
        v.assign(static_cast<size_t>(Pick(most)), V{});
        for (V& e : v) each(e);
    }
    void Clock(float& v, int, float step, uint32_t bits) { Real(v, 0.0f, step, bits); }
    template <class F> void Loose(F&& f) { f(); }
};

PlayerHudState SomeHud(std::mt19937_64& rng) {
    PlayerHudState h;
    HudFiller fill{ rng };
    net::VisitMatch(fill, h);
    net::VisitFeed(fill, h);
    net::VisitBoard(fill, h);
    net::VisitFast(fill, h);
    return h;
}

net::NetOwnHead SomeHead(std::mt19937_64& rng, uint32_t tick) {
    net::NetOwnHead h;
    HudFiller fill{ rng };
    net::VisitHead(fill, h);
    h.tick = tick;
    h.time_sec = static_cast<float>(tick) / 60.0f;
    return h;
}

using Packet = std::vector<uint8_t>;

// One of many ways to spoil a packet
Packet Spoil(const Packet& good, const Packet& other, std::mt19937_64& rng) {
    Packet p = good;
    const auto at = [&] { return static_cast<size_t>(rng() % std::max<size_t>(1u, p.size())); };
    switch (rng() % 8u) {
    case 0: p.resize(at()); break;
    case 1: for (size_t n = 1u + rng() % 40u; n-- > 0u;) p.push_back(static_cast<uint8_t>(rng())); break;
    case 2: for (size_t n = 1u + rng() % 6u; n-- > 0u && !p.empty();) p[at()] ^= static_cast<uint8_t>(1u << (rng() % 8u)); break;
    case 3: for (size_t n = 1u + rng() % 6u; n-- > 0u && !p.empty();) p[at()] = static_cast<uint8_t>(rng()); break;
    case 4: for (size_t k = at(); k < p.size(); ++k) p[k] = static_cast<uint8_t>(rng()); break;
    case 5: for (size_t k = at(), to = std::min(p.size(), k + 4u); k < to; ++k) p[k] = 0xFFu; break;
    case 6: { // one of the floats is not a number, or as large as they get
        static constexpr uint32_t kBad[] = { 0x7FC00000u, 0x7F800000u, 0xFF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu };
        if (p.size() >= 4u) std::memcpy(p.data() + (at() & ~size_t{ 3u }) % (p.size() - 3u), &kBad[rng() % std::size(kBad)], 4u);
        break;
    }
    default: for (size_t k = at(), n = 0u; k < p.size() && k < other.size() && n < 64u; ++k, ++n) p[k] = other[k]; break;
    }
    return p;
}

// Nobody has the name of somebody else, however many there are, and other people come to other matches
int TestTcNames() {
    for (const uint32_t set : { 0u, 1u, 2u, 77u, 4000000000u }) {
        std::unordered_set<std::string> all;
        for (uint32_t i = 0u; i < kMaxSoldiers; ++i) {
            char name[24];
            TcBotName(name, i, set);
            std::string low = name;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            CHECK(!low.empty() && low.size() < sizeof(name) - 1u && (i >= kTcBotTagCount || low.size() <= kTcNameMost), "A name is too long");
            for (const char c : low) CHECK(TcNameLetter(c), "A letter that no name may have");
            CHECK(all.insert(low).second, "Two soldiers have the same name");
        }
    }
    char one[24], other[24];
    uint32_t same = 0u;
    for (uint32_t i = 0u; i < 1000u; ++i) {
        TcBotName(one, i, 41u);
        TcBotName(other, i, 42u);
        same += std::strcmp(one, other) == 0 ? 1u : 0u;
    }
    CHECK(same < 20u, "The next match has the same names");
    CHECK(TcPlayerName("[A1c]Dog Tag") == "DogTag" && TcClanOf("[A1c]Dog Tag") == "A1c" && TcClanOf("DogTag").empty() && TcClanOf("[TooLong]Dog").empty() &&
              TcFullName("A1c", "Dog") == "[A1c]Dog" && TcFullName("", "Dog") == "Dog" && TcClanTag("a_[b]-3 4 5") == "ab34",
          "A clan tag stands in brackets in front of the name");
    CHECK(TcAiName("BareMinimum", "Claude Opus 5.6") == "AI-CL-O5.6-BareMinimum" && TcAiName("ai_BareMinimum", "Qwen4-35B-A3B") == "AI-QN4-BareMinimum" &&
              TcAiName(std::string(99u, 'x'), "Claude Opus 5.6").size() < kTcNameRoom, "What an AI player may be called");
    CHECK(TcPlayerName("  Dog Tag!_7 ") == "DogTag_7" && TcPlayerName("") == "Soldier" && TcPlayerName(std::string(99u, 'x')).size() == kTcNameMost, "What a player may be called");
    std::printf("[PASS] %u gamer tags: %u soldiers with different names\n", kTcBotTagCount, kMaxSoldiers);
    return 0;
}

int TestTcHudPackets() {
    using namespace net;
    std::mt19937_64 rng(20u);

    // 1. Whatever the server may show arrives as it was, over whatever was there before
    std::vector<Packet> good;
    size_t most_bytes[kHudParts + 1u] = {};
    for (uint32_t round = 0u; round < 400u; ++round) {
        const PlayerHudState hud = SomeHud(rng);
        PlayerHudState got = SomeHud(rng);
        for (size_t k = 0u; k < kHudParts; ++k) {
            const HudPart part = static_cast<HudPart>(k);
            const Packet sent = WriteHudPart(part, hud, false);
            CHECK(sent.size() <= kHudPacketBytes * kMaxHudPackets, "A part of the HUD can get longer than its packets");
            CHECK(ReadHudPart(part, sent.data(), sent.size(), got), "A part of the HUD that is in order was refused");
            CHECK(WriteHudPart(part, got, false) == sent, "A part of the HUD arrives changed");
            most_bytes[k] = std::max(most_bytes[k], sent.size());
            if (round < 40u) good.push_back(sent);
        }
        const NetOwnHead head = SomeHead(rng, round);
        NetOwnHead got_head = SomeHead(rng, round + 9u);
        const Packet own = WriteOwnState(head, hud);
        CHECK(own.size() + sizeof(PacketHeader) <= kMaxPacketBytes, "The own state does not fit into one packet");
        CHECK(ReadOwnState(own.data(), own.size(), got_head, got), "An own state that is in order was refused");
        CHECK(WriteOwnState(got_head, got) == own, "The own state arrives changed");
        most_bytes[kHudParts] = std::max(most_bytes[kHudParts], own.size());
        if (round < 40u) good.push_back(own);
    }

    // 2. Spoiled ones are refused and change nothing, or they are something that may be
    std::atomic<uint32_t> refused = 0u, taken = 0u;
    const auto spoil = [&](uint64_t seed) -> int {
        std::mt19937_64 rng(seed);
        PlayerHudState kept = SomeHud(rng);
        for (uint32_t i = 0u; i < 50000u; ++i) {
            const size_t which = static_cast<size_t>(rng() % good.size());
            const Packet bad = Spoil(good[which], good[static_cast<size_t>(rng() % good.size())], rng);
            const size_t kind = which % (kHudParts + 1u);
            NetOwnHead head;
            head.tick = 77u;
            if (kind < kHudParts) {
                const HudPart part = static_cast<HudPart>(kind);
                if (i % 64u != 0u) {
                    PlayerHudState into;
                    if (!ReadHudPart(part, bad.data(), bad.size(), into)) { ++refused; continue; }
                    ++taken;
                    const Packet again = WriteHudPart(part, into, false);
                    CHECK(ReadHudPart(part, again.data(), again.size(), into), "What was taken from a spoiled packet cannot be told on");
                    continue;
                }
                const Packet before = WriteHudPart(part, kept, false);
                if (!ReadHudPart(part, bad.data(), bad.size(), kept)) CHECK(WriteHudPart(part, kept, false) == before, "A refused part has changed the HUD");
            } else {
                const Packet before = WriteOwnState(head, kept);
                if (ReadOwnState(bad.data(), bad.size(), head, kept)) {
                    ++taken;
                    CHECK(std::isfinite(head.time_sec) && std::isfinite(head.view.pos.x) && std::isfinite(head.view.fwd.y) && head.view.fov_deg > 0.0f && head.view.near_m > 0.0f,
                          "A spoiled own state brings a view that cannot be");
                } else {
                    ++refused;
                    CHECK(WriteOwnState(head, kept) == before, "A refused own state has changed something");
                }
            }
        }
        return 0;
    };
    std::vector<std::thread> crew;
    std::atomic<int> wrong = 0;
    for (uint64_t t = 0u; t < 6u; ++t) crew.emplace_back([&, t] { wrong += spoil(100u + t); });
    for (std::thread& t : crew) t.join();
    if (wrong != 0) return 1;

    // 3. Parts in several packets: lost, doubled and mixed up ones never put together what was not sent
    HudPartsIn in;
    uint32_t whole = 0u;
    std::vector<std::pair<uint32_t, Packet>> air; // with the number of what they belong to
    std::vector<Packet> sent;
    for (uint32_t number = 1u; number <= 3000u; ++number) {
        Packet bytes(1u + rng() % (kHudPacketBytes * (1u + rng() % kMaxHudPackets)));
        for (uint8_t& b : bytes) b = static_cast<uint8_t>(rng());
        PktHudPartHeader h{};
        h.number = static_cast<uint16_t>(number * 40u); // past the end of its range now and then
        h.kind = static_cast<uint8_t>(number % kHudParts);
        h.packets = static_cast<uint8_t>((bytes.size() + kHudPacketBytes - 1u) / kHudPacketBytes);
        h.bytes = static_cast<uint16_t>(bytes.size());
        for (; h.packet < h.packets; ++h.packet) {
            const size_t from = h.packet * kHudPacketBytes, len = std::min<size_t>(kHudPacketBytes, bytes.size() - from);
            Packet p(sizeof(h) + len);
            std::memcpy(p.data(), &h, sizeof(h));
            std::memcpy(p.data() + sizeof(h), bytes.data() + from, len);
            if (rng() % 50u != 0u) air.push_back({ number, p });
            if (rng() % 20u == 0u) air.push_back({ number, p });
        }
        sent.push_back(std::move(bytes));
        while (air.size() > 12u) {
            const size_t k = static_cast<size_t>(rng() % std::min<size_t>(6u, air.size()));
            const uint32_t of = air[k].first;
            HudPart part = HudPart::Count;
            if (const Packet* const got = in.Take(air[k].second.data(), air[k].second.size(), part)) {
                CHECK(static_cast<uint32_t>(part) == of % kHudParts && *got == sent[of - 1u], "Packets of the HUD were put together to something that was never sent");
                ++whole;
            }
            air.erase(air.begin() + static_cast<ptrdiff_t>(k));
        }
        HudPart part = HudPart::Count;
        const Packet junk = Spoil(air.empty() ? Packet(20u) : air.back().second, sent.back(), rng);
        PktHudPartHeader j{};
        if (junk.size() >= sizeof(j)) std::memcpy(&j, junk.data(), sizeof(j));
        HudPartsIn alone;
        const Packet* const got = alone.Take(junk.data(), junk.size(), part);
        CHECK(!got || (got->size() == j.bytes && static_cast<size_t>(part) < kHudParts), "A spoiled packet of the HUD was put together wrongly");
    }
    CHECK(whole > 1500u, "Too few parts of the HUD arrive when some packets are lost");

    // 4. The marks on soldiers
    for (uint32_t i = 0u; i < 60000u; ++i) {
        std::vector<uint8_t> marks(1u + rng() % 4000u), got;
        for (uint8_t& m : marks) if (rng() % 9u == 0u) m = static_cast<uint8_t>(rng());
        if (i % 20u == 0u) {
            for (uint32_t from = 0u; from < marks.size(); from += kMaxMarksPerPacket) {
                const Packet p = WritePeopleMarks(marks, from, i);
                CHECK(p.size() + sizeof(PacketHeader) <= kMaxPacketBytes && ReadPeopleMarks(p.data(), p.size(), got), "Marks on soldiers were refused");
            }
            CHECK(got == marks, "The marks on soldiers arrive changed");
        }
        const Packet p = WritePeopleMarks(marks, static_cast<uint32_t>(rng() % marks.size()), i), bad = Spoil(p, p, rng);
        ReadPeopleMarks(bad.data(), bad.size(), got);
        CHECK(got.size() <= kMaxSoldiers, "Marks for more soldiers than there can be");
    }
    std::printf("[PASS] TC HUD: 400 filled ones arrive as they were (at most %zu, %zu, %zu and %zu bytes), 300000 spoiled packets: %u refused, %u harmless; %u of 3000 parts whole\n",
                most_bytes[0], most_bytes[1], most_bytes[2], most_bytes[3], refused.load(), taken.load(), whole);
    return 0;
}

// Somebody who talks to a server or a client without playing by the rules
struct Stranger {
    net::detail::UdpSocket sock;
    sockaddr_in to{};
    uint16_t id = 0u;

    bool Open(uint16_t port) {
        std::string err;
        return sock.Open(0u, false, false, &err, true) && net::detail::MakeSockAddr("127.0.0.1", port, to);
    }
    static Packet Make(net::PacketType type, const void* body, size_t n, uint16_t id, uint16_t version = net::kProtocolVersion) {
        net::PacketHeader h{};
        h.magic = net::kProtocolMagic;
        h.version = version;
        h.type = static_cast<uint8_t>(type);
        h.client_id = id;
        h.payload_size = static_cast<uint16_t>(n);
        Packet p(sizeof(h) + n);
        std::memcpy(p.data(), &h, sizeof(h));
        if (n > 0u) std::memcpy(p.data() + sizeof(h), body, n);
        return p;
    }
    void Send(const Packet& p) const { sock.SendTo(to, p.data(), p.size()); }
    template <class T> void Send(net::PacketType type, const T& body, uint16_t version = net::kProtocolVersion) const { Send(Make(type, &body, sizeof(body), id, version)); }
    bool Get(Packet& p, sockaddr_in& from) const {
        p.resize(2048u);
        const int n = sock.RecvFrom(p.data(), p.size(), from);
        p.resize(static_cast<size_t>(std::max(0, n)));
        return n >= 0;
    }
};

bool FiniteFrame(const RenderFrameData& f) {
    const auto ok = [](const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::fabs(v.x) < 1.0e7f && std::fabs(v.y) < 1.0e7f && std::fabs(v.z) < 1.0e7f; };
    if (!ok(f.camera_pos) || !ok(f.camera_fwd) || !ok(f.hud.pos) || !std::isfinite(f.hud.yaw) || !std::isfinite(f.hud.pitch) || !std::isfinite(f.camera_fov_deg)) return false;
    for (const SoldierInstance& s : f.soldiers) if (!ok(s.pos) || !std::isfinite(s.yaw)) return false;
    for (const VehicleRenderState& v : f.vehicles) if (!ok(v.pos)) return false;
    for (const TracerInstance& t : f.tracers) if (!ok(t.start) || !ok(t.end)) return false;
    for (const ControlPointState& c : f.control_points) if (!ok(c.pos)) return false;
    return f.soldiers.size() <= kMaxSoldiers && f.soldier_ids.size() == f.soldiers.size() && f.vehicles.size() <= kMaxVehicles;
}

// Walks ahead with a server far away, whose packets come and go unevenly: as evenly as without one, and in the end both are at
// the same place.
int TestTcSteps() {
    using namespace net;
    std::mt19937_64 rng(8u);
    const auto late = [&](double least, double most) { return least + (most - least) * static_cast<double>(rng() % 1000u) / 999.0; };
    const sim::StaticCollider walls;
    const TerrainData terrain;
    const std::vector<SoldierInstance> nobody;
    const TcMovementRules rules;
    constexpr double kTick = 1.0 / 60.0;
    for (const double picture : { 1.0 / 60.0, 1.0 / 144.0, 1.0 / 700.0 }) {
        TcJoin join;
        PlayerHudState hud;
        struct Press { double at; uint32_t seq; bool ahead; };
        struct Told { double at; Packet bytes; };
        std::vector<Press> to_server;
        std::vector<Told> to_player;
        NetOwnHead head;
        head.body.own_eyes = head.body.walks = true;
        head.body.ahead = 4.0f;
        head.body.feet = { 5.0f, 0.0f, 5.0f };
        head.view.there = true;
        head.view.pos = head.body.feet + Vec3{ 0.0f, 1.7f, 0.0f };
        head.view.fwd = { 0.0f, 0.0f, 1.0f };
        head.view.up = { 0.0f, 1.0f, 0.0f };
        double now = 0.0, tick_at = 0.0, sent_at = -1.0;
        float speed = 0.0f, was = head.body.feet.z, unevenness = 0.0f, apart = 0.0f;
        bool pressed = false;
        uint32_t seq = 1u;
        while (now < 6.0) {
            const double dt = picture * late(0.7, 1.3);
            now += dt;
            for (; tick_at <= now; tick_at += kTick) {
                while (!to_server.empty() && to_server.front().at <= tick_at) {
                    head.input_s = 0.0f;
                    head.input_seq = to_server.front().seq;
                    pressed = to_server.front().ahead;
                    to_server.erase(to_server.begin());
                }
                head.input_s += static_cast<float>(kTick);
                if (pressed) speed += (head.body.ahead - speed) * (1.0f - std::pow(1.0f - rules.gain[0], static_cast<float>(kTick) * 30.0f));
                else speed = std::max(0.0f, speed - rules.brake[0] * static_cast<float>(kTick));
                head.body.feet.z += speed * static_cast<float>(kTick);
                head.view.pos.z = head.body.feet.z;
                ++head.tick;
                head.time_sec += static_cast<float>(kTick);
                const double at = std::max(to_player.empty() ? 0.0 : to_player.back().at, tick_at + late(0.015, 0.035));
                to_player.push_back({ at, WriteOwnState(head, hud) });
            }
            while (!to_player.empty() && to_player.front().at <= now) {
                join.OwnState(to_player.front().bytes.data(), to_player.front().bytes.size(), true, hud);
                to_player.erase(to_player.begin());
            }
            const bool ahead = now > 1.0 && now < 5.0;
            if (now - sent_at >= kTick) {
                to_server.push_back({ std::max(to_server.empty() ? 0.0 : to_server.back().at, now + late(0.015, 0.035)), seq, ahead });
                join.Sent(seq++);
                sent_at = now;
            }
            join.Walk(ahead ? 1.0f : 0.0f, 0.0f, false, static_cast<float>(dt), walls, terrain, nobody, 1u);
            join.Step(static_cast<float>(dt));
            const float z = join.Feet().z;
            if (now > 2.0 && now < 5.0) unevenness = std::max(unevenness, std::fabs((z - was) - head.body.ahead * static_cast<float>(dt)));
            if (now > 5.8) apart = std::fabs(z - head.body.feet.z);
            was = z;
        }
        if (unevenness > 0.006f || apart > 0.01f || head.body.feet.z < 18.0f) {
            std::printf("[FAIL] TC steps at %.0f pictures a second: %.1f mm off in one picture, in the end %.1f mm apart, went %.1f m\n",
                        1.0 / picture, unevenness * 1000.0f, apart * 1000.0f, head.body.feet.z - 5.0f);
            return 1;
        }
    }
    // With a gun on its bipod the view stops where the server would stop it, without asking there first
    {
        TcJoin join;
        PlayerHudState hud;
        NetOwnHead head;
        head.body.own_eyes = true;
        head.body.yaw = 3.0f;
        head.body.range = { -0.52f, 0.26f, 3.0f, 0.785f };
        head.view.there = true;
        head.time_sec = 1.0f;
        const Packet told = WriteOwnState(head, hud);
        join.OwnState(told.data(), told.size(), true, hud);
        join.Step(0.01f);
        for (int i = 0; i < 100; ++i) join.Turn(0.05f, 0.05f);
        const float left = wrap_angle(join.Yaw() - 3.0f), up = join.Pitch();
        for (int i = 0; i < 100; ++i) join.Turn(-0.05f, -0.05f);
        const float right = wrap_angle(join.Yaw() - 3.0f), down = join.Pitch();
        CHECK(std::fabs(left - 0.785f) < 0.01f && std::fabs(right + 0.785f) < 0.01f, "On a bipod a joined player can turn too far");
        CHECK(std::fabs(up - 0.26f) < 0.01f && std::fabs(down + 0.52f) < 0.01f, "On a bipod a joined player can look too far up or down");
    }
    std::printf("[PASS] TC steps: even at 60, 144 and 700 pictures a second with packets that are 15 to 35 ms late, and the view keeps to its range\n");
    return 0;
}

// What happens is told once, whatever becomes of the packets
int TestTcEvents() {
    using namespace net;
    std::mt19937_64 rng(31u);
    const auto way = [&] {
        const float round = static_cast<float>(rng() % 6283u) * 0.001f, steep = static_cast<float>(rng() % 3000u) * 0.001f - 1.5f;
        return Vec3{ std::sin(round) * std::cos(steep), std::sin(steep), std::cos(round) * std::cos(steep) };
    };
    const auto close = [](const Vec3& a, const Vec3& b, float most) { return distance(a, b) <= most; };

    // 1. Every kind of it arrives as it was
    std::vector<Packet> good;
    for (uint32_t round = 0u; round < 300u; ++round) {
        TcHappenings h;
        HudFiller fill{ rng };
        VisitHappenings(fill, h);
        for (TcFxEvent& e : h.fx_events) { e.dir = way(); e.ground_dir = way(); }
        for (TcShotEvent& e : h.shots) e.dir = way();
        for (TcImpactEvent& e : h.impacts) { e.normal = way(); e.travel = way(); }
        for (TcFlight& e : h.flights) e.dir = way();
        HudWriter w;
        VisitHappenings(w, h);
        const Packet bytes = w.to.Done();
        HudReader r(bytes.data(), bytes.size());
        TcHappenings got;
        VisitHappenings(r, got);
        CHECK(r.Done(), "A parcel that is in order was refused");
        bool same = got.number == h.number && got.passing == h.passing && got.announcements.size() == h.announcements.size() && got.voices.size() == h.voices.size() &&
                    got.named_sounds.size() == h.named_sounds.size() && got.fx_events.size() == h.fx_events.size() && got.shots.size() == h.shots.size() &&
                    got.impacts.size() == h.impacts.size() && got.flights.size() == h.flights.size() && got.flies == h.flies && got.time_sec == h.time_sec;
        CHECK(same, "Something is missing in a parcel");
        for (size_t i = 0u; i < h.announcements.size(); ++i) {
            const TcAnnounceEvent &a = h.announcements[i], &b = got.announcements[i];
            same = same && a.line == b.line && a.team == b.team && a.arg == b.arg;
        }
        for (size_t i = 0u; i < h.voices.size(); ++i) {
            const TcVoiceEvent &a = h.voices[i], &b = got.voices[i];
            same = same && a.line == b.line && a.team == b.team && a.voice == b.voice && a.soldier == b.soldier && a.by_player == b.by_player && a.radio == b.radio && close(a.pos, b.pos, 0.1f);
        }
        for (size_t i = 0u; i < h.named_sounds.size(); ++i) {
            const TcNamedSound &a = h.named_sounds[i], &b = got.named_sounds[i];
            same = same && a.sound == b.sound && a.event == b.event && std::fabs(a.volume - b.volume) < 0.02f && close(a.pos, b.pos, 0.1f);
        }
        for (size_t i = 0u; i < h.fx_events.size(); ++i) {
            const TcFxEvent &a = h.fx_events[i], &b = got.fx_events[i];
            same = same && a.fx == b.fx && a.ground == b.ground && std::fabs(a.scale - b.scale) < 0.01f && close(a.pos, b.pos, 0.01f) && close(a.dir, b.dir, 0.01f) &&
                   (a.ground == TcSurface::Count || (close(a.ground_pos, b.ground_pos, 0.01f) && close(a.ground_dir, b.ground_dir, 0.01f)));
        }
        for (size_t i = 0u; i < h.shots.size(); ++i) {
            const TcShotEvent &a = h.shots[i], &b = got.shots[i];
            same = same && a.soldier == b.soldier && a.team == b.team && a.weapon == b.weapon && a.held == b.held && a.under == b.under && a.silenced == b.silenced &&
                   a.by_player == b.by_player && std::fabs(a.speed - b.speed) < 0.6f && close(a.pos, b.pos, 0.01f) && close(a.dir, b.dir, 0.01f);
        }
        for (size_t i = 0u; i < h.impacts.size(); ++i) {
            const TcImpactEvent &a = h.impacts[i], &b = got.impacts[i];
            same = same && a.surface == b.surface && a.kind == b.kind && a.by_player == b.by_player && close(a.pos, b.pos, 0.01f) && close(a.normal, b.normal, 0.01f) && close(a.travel, b.travel, 0.01f);
        }
        for (size_t i = 0u; i < h.flights.size(); ++i) {
            const TcFlight &a = h.flights[i], &b = got.flights[i];
            same = same && a.id == b.id && a.kind == b.kind && a.burns == b.burns && a.charged == b.charged && close(a.pos, b.pos, 0.01f) && close(a.dir, b.dir, 0.01f);
        }
        CHECK(same, "What happens arrives changed");
    }

    // 2. From one side to the other, on a line that loses, repeats and mixes up packets
    uint32_t lost = 0u, told = 0u, most = 0u;
    double bytes_sent = 0.0;
    for (const uint32_t bad_line : { 0u, 1u }) {
        TcEventsOut out;
        TcEventsIn in;
        std::vector<Packet> on_the_way;
        std::vector<uint8_t> heard(20000u, uint8_t{ 0u });
        int32_t who = 0;
        for (uint32_t tick = 0u; tick < 3000u; ++tick) {
            RenderFrameData f;
            f.time_sec = static_cast<float>(tick) / 60.0f;
            const uint32_t many = tick % 500u == 7u ? 100u : 1u; // now and then a lot at once
            if (tick < 2990u) {
                for (uint32_t n = static_cast<uint32_t>(rng() % (many + 2u)); n-- > 0u;) {
                    TcVoiceEvent v;
                    v.soldier = who++;
                    v.pos = { static_cast<float>(rng() % 50u), 0.0f, 0.0f };
                    f.voices.push_back(v);
                }
                for (uint32_t n = static_cast<uint32_t>(rng() % (many * 2u)); n-- > 0u;) f.fx_events.push_back({});
                for (uint32_t n = static_cast<uint32_t>(rng() % (many * 5u)); n-- > 0u;) f.shots.push_back({});
                for (uint32_t n = static_cast<uint32_t>(rng() % (many * 5u)); n-- > 0u;) f.impacts.push_back({});
                f.flights.push_back({ 5u, { static_cast<float>(tick) * 0.05f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, TcFlight::Rocket });
            }
            for (const Packet& p : out.Packets(f)) {
                CHECK(p.size() + sizeof(PacketHeader) <= kMaxPacketBytes, "What happens does not fit into its packet");
                bytes_sent += static_cast<double>(p.size() + sizeof(PacketHeader) + 28u);
                if (good.size() < 200u) good.push_back(p);
                if (bad_line != 0u && rng() % 10u == 0u) continue;
                on_the_way.push_back(p);
                if (bad_line != 0u && rng() % 5u == 0u) on_the_way.push_back(p);
            }
            if (bad_line != 0u && rng() % 3u == 0u) continue;
            if (bad_line != 0u) std::shuffle(on_the_way.begin(), on_the_way.end(), rng);
            for (const Packet& p : on_the_way) in.Take(p.data(), p.size());
            on_the_way.clear();
            RenderFrameData shown;
            in.Show(shown, (static_cast<double>(tick) - 1.5) / 60.0);
            for (const TcVoiceEvent& v : shown.voices) if (v.soldier >= 0 && v.soldier < 20000) ++heard[static_cast<size_t>(v.soldier)];
            if (bad_line == 0u && tick > 20u && tick < 2985u) {
                CHECK(shown.flights.size() == 1u && std::fabs(shown.flights[0].pos.x - (static_cast<float>(tick) - 1.5f) * 0.05f) < 0.015f, "A rocket is not where it flies");
            }
            RenderFrameData later;
            in.Show(later, static_cast<double>(tick) / 60.0);
            CHECK(later.voices.empty() && later.fx_events.empty() && later.shots.empty() && later.impacts.empty(), "What has happened is told twice");
            if (tick == 2999u) CHECK(shown.flights.empty(), "Something flies on for ever");
        }
        for (int32_t i = 0; i < who; ++i) {
            most = std::max<uint32_t>(most, heard[static_cast<size_t>(i)]);
            told += heard[static_cast<size_t>(i)] != 0u ? 1u : 0u;
            if (heard[static_cast<size_t>(i)] == 0u) {
                CHECK(bad_line != 0u, "A voice got lost on a good line");
                ++lost;
            }
        }
    }
    CHECK(most == 1u, "Somebody is heard twice");
    CHECK(lost * 25u < told, "Too much gets lost on a bad line");

    // 3. Made up and spoiled ones
    uint32_t shown_ones = 0u;
    for (uint32_t i = 0u; i < 200000u; ++i) {
        static thread_local TcEventsIn in;
        if (i % 50u == 0u) in = {};
        const Packet bad = Spoil(good[static_cast<size_t>(rng() % good.size())], good[static_cast<size_t>(rng() % good.size())], rng);
        in.Take(bad.data(), bad.size());
        if (i % 3u != 0u) continue;
        RenderFrameData f;
        in.Show(f, static_cast<double>(rng() % 100u) * 0.1);
        CHECK(f.voices.size() <= 256u && f.fx_events.size() <= 256u && f.flights.size() <= kMostFlying, "Spoiled packets pile up");
        for (const TcFlight& a : f.flights) CHECK(std::isfinite(a.pos.x + a.pos.y + a.pos.z + a.dir.x), "Something flies nowhere");
        for (const TcVoiceEvent& v : f.voices) CHECK(v.line < TcVoice::Count && v.soldier <= static_cast<int32_t>(kMaxSoldiers), "A voice that cannot be");
        shown_ones += f.voices.empty() && f.shots.empty() && f.impacts.empty() ? 0u : 1u;
    }
    std::printf("[PASS] TC events: 300 parcels arrive as they were; %u voices heard once, %u lost on a line that loses every tenth packet; 200000 spoiled packets, %u pictures with something from them\n",
                told, lost, shown_ones);
    (void)bytes_sent;
    return 0;
}

// What everybody holds and does, and the guns on the ground
int TestTcLooks() {
    using namespace net;
    using Does = SoldierLook::Does;
    using Kind = HeldItemKey::Kind;
    std::mt19937_64 rng(11u);
    const auto some = [&](uint32_t n) { return static_cast<uint8_t>(rng() % n); };
    const auto share = [&] { return static_cast<float>(rng() % 100001u) * 1.0e-5f; };
    const auto some_item = [&] {
        HeldItemKey k;
        k.kind = static_cast<Kind>(some(4u));
        k.team = static_cast<uint8_t>(1u + some(2u));
        if (k.kind == Kind::None) return k;
        k.id = some(k.kind == Kind::Primary ? static_cast<uint32_t>(PrimaryWeaponId::Count) : (k.kind == Kind::Sidearm ? static_cast<uint32_t>(kTcSidearmCount) : static_cast<uint32_t>(KitGadgetId::Count)));
        k.optic = some(static_cast<uint32_t>(OpticAttachment::Count));
        k.slot2 = some(static_cast<uint32_t>(UnderbarrelAttachment::Count));
        k.slot3 = some(static_cast<uint32_t>(BarrelAttachment::Count));
        k.launcher = some(3u);
        k.camo = some(20u);
        return k;
    };
    const auto some_gun = [&] {
        HeldItemKey k;
        while (k.kind == Kind::None) k = some_item();
        return k;
    };
    const auto some_look = [&] {
        SoldierLook l;
        l.item = some_item();
        l.gone = some(9u) == 0u;
        l.flies = some(9u) == 0u;
        l.does = static_cast<Does>(some(static_cast<uint32_t>(Does::Count)));
        l.which = static_cast<uint8_t>(l.does == Does::Scene ? 1u + some(24u) : (l.does == Does::Rises ? 1u + some(2u) : (l.does == Does::Falls ? some(200u) : 0u)));
        l.since = 5.0f * share();
        l.lasts = l.does == Does::Reloads || l.does == Does::Falls ? 4.0f * share() : 0.0f;
        l.pitch = share() * 3.0f - 1.5f;
        l.way = share() * 6.2f - 3.1f;
        l.pace = share() * 7.0f;
        l.bipod = some(4u) == 0u;
        if (some(3u) == 0u) l.hit = 1.2f * share();
        l.hit_side = some(4u);
        l.hit_row = some(4u);
        if (l.does == Does::Climbs) {
            ClimbLook& c = l.climb;
            c.way = static_cast<ClimbLook::Way>(1u + some(3u));
            c.from = Vec3{ share() - 0.5f, 0.2f * share() - 0.1f, share() - 0.5f } * 4000.0f;
            c.yaw = share() * 6.2f - 3.1f;
            c.whole = 0.2f + share();
            c.edge = 2.0f * share();
            c.far_edge = c.edge + 2.0f * share();
            c.top = 2.4f * share();
            c.along = 5.0f * share();
            c.end = 4.0f * share() - 2.0f;
            c.hand = 2.4f * share();
            c.aside = some(4u);
            c.Round(); // both sides pose the body by what has travelled
        }
        return l;
    };
    const auto same = [](const SoldierLook& a, const SoldierLook& b) {
        return a.item == b.item && a.gone == b.gone && a.flies == b.flies && a.does == b.does && a.which == b.which && std::fabs(a.lasts - b.lasts) < 0.03f &&
               a.climb == b.climb && a.bipod == b.bipod && (a.hit < 0.0f) == (b.hit < 0.0f) && std::fabs(a.hit - b.hit) < 0.03f && a.hit_side == b.hit_side && a.hit_row == b.hit_row;
    };

    // 1. Where they are goes with where they look and which way they move
    for (int i = 0; i < 20000; ++i) {
        const SoldierLook l = some_look();
        SoldierInstance s{};
        s.pos = Vec3{ share(), share(), share() } * 1000.0f - Vec3{ 500.0f, 500.0f, 500.0f };
        s.yaw = share() * 6.2f;
        s.team_and_flags = pack_soldier_flags(1u, 0u, i % 3 == 0, false, i % 5 == 0, false, 2u, 0.4f, saturate(l.pace / 4.8f), 1u);
        SoldierLook got;
        const SoldierInstance back = UnpackSoldier16(PackSoldier16(s, 3u, 4u, 64.0f, &l), nullptr, nullptr, 64.0f, &got);
        CHECK(distance(back.pos, s.pos) < 0.015f && std::fabs(wrap_angle(back.yaw - s.yaw)) < 0.02f, "A place arrives changed");
        if (i % 5 == 0) {
            CHECK(back.team_and_flags == UnpackSoldier16(PackSoldier16(s)).team_and_flags, "How somebody has died does not arrive");
            continue;
        }
        CHECK(std::fabs(got.pitch - l.pitch) < 0.01f && std::fabs(wrap_angle(got.way - l.way)) < 0.02f && std::fabs(got.pace - l.pace) < 0.02f, "Where somebody looks or goes arrives changed");
        CHECK((back.team_and_flags & 0xFFFFFFu) == (s.team_and_flags & 0xFFFFFFu) && std::fabs(static_cast<float>(back.team_and_flags >> 24u) - static_cast<float>(s.team_and_flags >> 24u)) < 3.0f,
              "What is known of a soldier arrives changed");
    }

    // 2. A packet arrives as it was, or not at all
    uint32_t refused = 0u, taken = 0u;
    for (uint32_t i = 0u; i < 40000u; ++i) {
        std::vector<ToldLook> looks(some(12u)), looks2;
        std::vector<LyingGun> guns(some(4u)), guns2;
        for (ToldLook& t : looks) t = { static_cast<uint32_t>(rng() % kMaxSoldiers), some_look() };
        for (LyingGun& g : guns) {
            g.id = static_cast<uint32_t>(rng() & 0xFFFFu);
            g.item = some_item();
            g.pos = Vec3{ share(), share(), share() } * 800.0f;
            g.rot = Quat{ share() - 0.5f, share() - 0.5f, share() - 0.5f, share() - 0.4f }.normalized();
            g.left = 30.0f * share();
        }
        const Packet p = WriteLooks(i, looks, guns);
        uint32_t tick = 0u;
        CHECK(ReadLooks(p.data(), p.size(), tick, looks2, guns2) && tick == i && looks2.size() == looks.size() && guns2.size() == guns.size(), "A packet of looks was refused");
        for (size_t k = 0u; k < looks.size(); ++k) CHECK(looks[k].who == looks2[k].who && same(looks[k].look, looks2[k].look) && std::fabs(looks[k].look.since - looks2[k].look.since) < 0.02f, "A look arrives changed");
        for (size_t k = 0u; k < guns.size(); ++k) {
            const Quat &a = guns[k].rot, &b = guns2[k].rot;
            CHECK(guns[k].id == guns2[k].id && guns[k].item == guns2[k].item && distance(guns[k].pos, guns2[k].pos) < 0.03f, "A gun on the ground arrives changed");
            CHECK(std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) > 0.9998f, "A gun on the ground arrives turned");
        }
        const Packet bad = Spoil(p, p, rng);
        const bool good = ReadLooks(bad.data(), bad.size(), tick, looks2, guns2);
        (good ? taken : refused)++;
        for (const ToldLook& t : looks2) CHECK(t.who < kMaxSoldiers && t.look.does < Does::Count && t.look.item.id < 128u && std::isfinite(t.look.since) && t.look.climb.whole < 1.3f && t.look.climb.edge < 5.2f && std::fabs(t.look.climb.top) < 2.6f, "A spoiled packet of looks makes nonsense");
        for (const LyingGun& g : guns2) CHECK(std::isfinite(g.pos.x + g.pos.y + g.pos.z + g.rot.x + g.rot.y + g.rot.z + g.rot.w), "A spoiled packet of looks makes nonsense of a gun");
    }

    // 3. A match of 300 on a line that loses every tenth packet, for somebody who was there from the start and somebody who comes later
    LooksOut out;
    LooksIn first, later;
    RenderFrameData f;
    std::vector<SoldierLook> now(300u);
    for (uint32_t i = 0u; i < 300u; ++i) {
        f.soldier_ids.push_back(i);
        now[i] = some_look();
    }
    size_t bytes = 0u, packets = 0u;
    uint32_t wrong = 0u, asked = 0u, late_wrong = 0u, clocks = 0u;
    double off = 0.0;
    std::vector<uint32_t> since(300u, 0u);
    uint32_t next_gun = 1u;
    constexpr uint32_t kTicks = 3600u;
    for (uint32_t tick = 1u; tick <= kTicks; ++tick) {
        f.time_sec = static_cast<float>(tick) / 60.0f;
        const bool quiet = tick > kTicks - 300u;
        for (uint32_t i = 0u; i < 300u; ++i) {
            now[i].since += 1.0f / 60.0f;
            if (now[i].hit >= 0.0f && (now[i].hit += 1.0f / 60.0f) > 1.17f) now[i].hit = -1.0f;
            if (!quiet && rng() % 90u == 0u) { // everybody does something else every second and a half
                now[i] = some_look();
                now[i].since = 0.0f;
                since[i] = tick;
            }
        }
        f.soldier_looks = now;
        if (tick < kTicks - 60u) std::erase_if(f.lying_guns, [](const LyingGun& g) { return g.left <= 0.1f; }); // in the last second none is taken away
        if (!quiet && rng() % 40u == 0u) f.lying_guns.push_back({ next_gun++, some_gun(), Vec3{ share() * 100.0f, 70.0f, share() * 100.0f }, Quat{ 0.0f, 0.0f, 0.0f, 1.0f }, 15.0f });
        for (LyingGun& g : f.lying_guns) {
            g.left -= 1.0f / 60.0f;
            g.pos.y = std::max(65.0f, g.pos.y - 4.0f / 60.0f);
        }
        for (const Packet& p : out.Take(f, tick)) {
            CHECK(p.size() + sizeof(PacketHeader) <= kMaxPacketBytes, "A packet of looks is too large");
            bytes += p.size() + sizeof(PacketHeader) + 28u;
            ++packets;
            if (rng() % 10u != 0u) first.Take(p.data(), p.size());
            if (tick > 1800u && rng() % 10u != 0u) later.Take(p.data(), p.size());
        }
        if (tick == 1800u) for (const Packet& p : out.Everything()) later.Take(p.data(), p.size());
        first.Step(1.0f / 60.0f);
        later.Step(1.0f / 60.0f);
        for (uint32_t i = 0u; i < 300u && tick > 60u; ++i) {
            if (tick - since[i] < 6u) continue; // it may still be on its way
            ++asked;
            const SoldierLook a = first.Of(i);
            wrong += same(a, now[i]) ? 0u : 1u;
            if (same(a, now[i]) && a.does != Does::Nothing) { off += std::fabs(a.since - now[i].since); ++clocks; }
            if (tick > 1860u) late_wrong += same(later.Of(i), now[i]) ? 0u : 1u;
        }
    }
    for (uint32_t i = 0u; i < 300u; ++i) CHECK(same(first.Of(i), now[i]) && same(later.Of(i), now[i]), "Not everything gets there in the end");
    for (const LooksIn* in : { &first, &later }) {
        std::vector<LyingGun> guns;
        in->Guns(guns);
        CHECK(guns.size() == f.lying_guns.size(), ("Guns on the ground are missing, or there are too many: " + std::to_string(guns.size()) + " instead of " + std::to_string(f.lying_guns.size()) + (in == &later ? " for somebody who came later" : "")).c_str());
        for (const LyingGun& g : guns) {
            const auto there = std::find_if(f.lying_guns.begin(), f.lying_guns.end(), [&](const LyingGun& k) { return k.id == g.id; });
            CHECK(there != f.lying_guns.end() && there->item == g.item && distance(there->pos, g.pos) < 0.05f, "A gun lies somewhere else for a joined player");
        }
    }
    CHECK(wrong * 100u < asked * 2u && late_wrong * 100u < asked, "Lost packets show too many people with something else in their hands");
    std::printf("[PASS] TC looks: %u spoiled packets refused, %u harmless; with every tenth packet lost %.2f %% are wrong for a moment, clocks %.0f ms off, %.1f KB/s for 300 busy soldiers\n", refused, taken,
                100.0 * wrong / asked, 1000.0 * off / std::max(1u, clocks), static_cast<double>(bytes) / 1024.0 / (kTicks / 60.0));
    return 0;
}

// What somebody has done for the career they keep at home: all of it, once, in order, over a line that loses, doubles and swaps
int TestTcLetters() {
    using namespace net;
    std::mt19937_64 rng(7u);
    const auto some = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };
    const auto word = [&] { return "word" + std::to_string(some(1000u)); };
    const auto some_deed = [&] {
        TcDeed d;
        d.kind = static_cast<TcDeed::Kind>(some(static_cast<uint32_t>(TcDeed::Kind::Count)));
        if (d.kind == TcDeed::Kind::Stat || d.kind == TcDeed::Kind::Points) {
            d.cls = static_cast<uint8_t>(some(4u));
            d.amount = static_cast<int32_t>(some(5000u));
        }
        if (d.kind == TcDeed::Kind::Stat) {
            d.stat = static_cast<uint8_t>(some(static_cast<uint32_t>(kTcStatCount)));
            d.x = static_cast<int16_t>(some(400u)) - 1;
            d.y = static_cast<int16_t>(some(400u)) - 1;
        }
        if (d.kind == TcDeed::Kind::Tags) {
            CopyFixedStr(d.name, sizeof(d.name), word());
            d.tags.left = static_cast<uint16_t>(some(500u));
            d.tags.kind = static_cast<TcTagKind>(some(static_cast<uint32_t>(TcTagKind::Count)));
        }
        return d;
    };
    const auto some_report = [&] {
        TcRoundReport r;
        r.mod = "TC";
        r.map = "MP_Subway";
        r.over = true;
        r.winner = 2u;
        r.results[0] = 25;
        r.seconds = 1200;
        r.best_squad = "BRAVO";
        for (uint32_t i = 0u, n = some(128u); i < n; ++i) {
            TcDeeds p;
            p.name = word();
            p.mind = static_cast<TcPlayedBy>(some(static_cast<uint32_t>(TcPlayedBy::Count)));
            if (p.mind == TcPlayedBy::Ai) {
                p.model = word();
                p.effort = word().substr(0u, 15u);
            }
            p.you = i == 3u;
            p.team = static_cast<uint8_t>(1u + some(2u));
            p.score = static_cast<int32_t>(some(20000u));
            p.kills = static_cast<int32_t>(some(80u));
            p.seconds = static_cast<int32_t>(some(3000u));
            p.of_you = static_cast<int32_t>(some(3u));
            for (uint32_t k = some(4u); k > 0u; --k) p.guns.push_back({ word(), static_cast<int32_t>(some(30u)) });
            r.people.push_back(std::move(p));
        }
        return r;
    };
    const auto packed = [](const auto& what) {
        HudWriter w;
        if constexpr (requires { what.people; }) VisitReport(w, what);
        else for (const TcDeed& d : what) VisitDeed(w, d);
        return w.to.Done();
    };

    LettersOut out;
    LettersIn in;
    LettersRead read;
    std::vector<TcDeed> done;
    std::vector<TcRoundReport> reports;
    std::vector<std::vector<uint8_t>> line;
    std::vector<Letter> opened;
    uint64_t now = 1u;
    size_t bytes = 0u, sent = 0u;
    bool too_large = false;
    for (int tick = 0; tick < 6000; ++tick) {
        now += 16667u;
        if (tick < 5400 && some(6u) == 0u) {
            std::vector<TcDeed> some_of_them(1u + some(kDeedsPerLetter));
            for (TcDeed& d : some_of_them) done.push_back(d = some_deed());
            out.Put(WriteDeeds(some_of_them.data(), some_of_them.size()));
        }
        if (tick % 1000 == 500) for (Letter& l : WriteReport(reports.emplace_back(some_report()))) out.Put(std::move(l));
        out.Send(now, [&](const uint8_t* p, size_t n) {
            too_large |= n + sizeof(PacketHeader) > kMaxPacketBytes;
            bytes += n;
            ++sent;
            for (uint32_t copies = some(8u) == 0u ? 2u : (some(4u) == 0u ? 0u : 1u); copies > 0u; --copies) line.emplace_back(p, p + n);
        });
        while (!line.empty() && some(5u) != 0u) { // not in the order in which they were sent
            const size_t k = some(static_cast<uint32_t>(line.size()));
            in.Take(line[k].data(), line[k].size(), opened);
            line.erase(line.begin() + static_cast<std::ptrdiff_t>(k));
        }
        for (const Letter& l : opened) read.Open(l);
        opened.clear();
        if (some(2u) == 0u) out.Arrived(in.Next());
    }
    CHECK(!too_large, "A letter is too large for a packet");
    CHECK(out.Waiting() == 0u, "The letters pile up");
    CHECK(read.deeds.size() == done.size() && packed(read.deeds) == packed(done), "What somebody has done arrives " + std::to_string(read.deeds.size()) + " times instead of " +
          std::to_string(done.size()) + ", or in another order");
    CHECK(read.reports.size() == reports.size(), "A report of a round gets lost");
    for (size_t i = 0u; i < reports.size(); ++i) CHECK(packed(read.reports[i]) == packed(reports[i]), "A report of a round is not the one that was sent");

    // Anything may come: nothing of it may break the program, and what is no letter counts nothing
    uint32_t refused = 0u, taken = 0u;
    for (int k = 0; k < 40000; ++k) {
        std::vector<TcDeed> few(1u + some(kDeedsPerLetter));
        for (TcDeed& d : few) d = some_deed();
        Letter l = k % 40 == 0 ? WriteReport(some_report()).front() : WriteDeeds(few.data(), few.size());
        if (some(3u) == 0u) l.resize(some(static_cast<uint32_t>(l.size()) + 1u));
        for (uint32_t n = some(4u); n > 0u && !l.empty(); --n) l[some(static_cast<uint32_t>(l.size()))] = static_cast<uint8_t>(rng());
        LettersRead other;
        other.Open(l);
        (other.deeds.empty() && other.reports.empty() ? refused : taken) += 1u;
        for (const TcDeed& d : other.deeds) CHECK(d.stat < kTcStatCount && d.cls < 4u && d.amount >= 0 && d.x >= -1 && d.y >= -1, "Nonsense gets into a career");
        LettersIn nobody;
        nobody.Take(l.data(), l.size(), opened);
        opened.clear();
    }
    std::printf("[PASS] TC letters: %zu deeds and %zu reports in order over a bad line, %zu packets, %.1f KB/s; %u spoiled letters refused, %u harmless\n", done.size(), reports.size(), sent,
                static_cast<double>(bytes) / 1024.0 / 100.0, refused, taken);
    return 0;
}

int TestTcJoined() {
    constexpr uint16_t kPort = 17681, kDisc = 17682;
    using namespace net;
    std::mt19937_64 rng(5u);
    std::string err;
    MatchConfig cfg;
    cfg.mod_name = "TC";
    cfg.map_name = "MP_Subway";
    cfg.mode = GameMode::Conquest;
    cfg.port = kPort;
    LoadedLevel level;
    level.mod_name = cfg.mod_name;
    level.map_name = cfg.map_name;

    NetServer server;
    NetClient plays, looks;
    CHECK(server.Start(cfg, kDisc, &err, true) && plays.Init(&err) && looks.Init(&err), ("TC server failed: " + err).c_str());

    // The server's match: seven soldiers, of whom 2 and 5 are not to be seen
    RenderFrameData frame, mine, theirs;
    frame.hud = SomeHud(rng);
    frame.hud.tc.active = true;
    frame.hud.tc.remote = TcRemoteView::EodBot;
    frame.hud.tc.remote_state.near01 = 1.0f;
    frame.hud.tc.launcher_under_gun = true;
    frame.hud.tc.kill_rows.assign(2u, {});
    frame.hud.tc.kill_rows[0].by_you = frame.hud.tc.kill_rows[0].passed = true; // stands in the middle of the screen only
    frame.hud.tc.round_end = {};
    frame.hud.player_alive = false;
    frame.hud.round_over = false;
    frame.hud.player_team = 1u;
    frame.stats.total_soldiers = 7u;
    for (const uint32_t who : { 0u, 1u, 3u, 4u, 6u }) {
        SoldierInstance s{};
        s.pos = { 10.0f * static_cast<float>(who), 5.0f, 40.0f };
        s.team_and_flags = who % 2u == 0u ? 1u : 2u;
        s.hp_frac = 1.0f;
        frame.soldiers.push_back(s);
        frame.soldier_ids.push_back(who);
        frame.soldier_iff_flags.push_back(static_cast<uint8_t>(who == 3u ? 0x02u : (who == 4u ? 0x01u : 0u)));
    }
    frame.camera_pos = { 0.0f, 6.7f, 0.0f };
    frame.camera_fwd = { 0.0f, 0.0f, 1.0f };
    frame.camera_up = { 0.0f, 1.0f, 0.0f };
    frame.camera_fov_deg = 70.0f;
    frame.near_plane = 0.05f;
    frame.own_body.feet = { 0.0f, 5.0f, 0.0f };

    uint32_t tick = 100u;
    bool away = true, seen_all = false;
    std::vector<ClientDeployEvent> deploys;
    std::vector<ClientInputPacket> inputs;
    const auto pass = [&](int polls) {
        for (int i = 0; i < polls; ++i) {
            ClientInputPacket in;
            bool has = false;
            std::vector<ClientDeployEvent> now;
            server.Poll(1.0f / 60.0f, &now, &in, &has);
            deploys.insert(deploys.end(), now.begin(), now.end());
            if (has) inputs.push_back(in);
            ++tick;
            frame.time_sec = static_cast<float>(tick) / 60.0f;
            server.BroadcastSnapshot(frame, tick, away);
            frame.hud.tc.spot_denied = false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            seen_all = plays.Poll(1.0f / 60.0f, mine, &level);
            looks.Poll(1.0f / 60.0f, theirs, &level);
        }
    };
    CHECK(plays.Connect("127.0.0.1", kPort, "[A1c]First", &err), "The first player cannot join");
    for (int i = 0; i < 100 && !plays.IsConnected(); ++i) pass(1);
    // Half of what a whole tower has to break is in pieces before the second one comes
    const auto smash = [&](int things) {
        for (; things > 0; --things) {
            const uint32_t at = static_cast<uint32_t>(rng() % 1900u);
            const uint64_t pieces = rng() & rng();
            const auto known = std::find_if(frame.piece_masks.begin(), frame.piece_masks.end(), [&](const PieceMaskState& m) { return m.placement_idx == at; });
            if (known == frame.piece_masks.end()) frame.piece_masks.push_back({ at, pieces }); else known->hidden |= pieces;
        }
        ++frame.piece_mask_version;
    };
    const auto same_holes = [&](const RenderFrameData& f) {
        const auto sorted = [](std::vector<PieceMaskState> list) {
            std::sort(list.begin(), list.end(), [](const PieceMaskState& a, const PieceMaskState& b) { return a.placement_idx < b.placement_idx; });
            return list;
        };
        const std::vector<PieceMaskState> a = sorted(f.piece_masks), b = sorted(frame.piece_masks);
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const PieceMaskState& x, const PieceMaskState& y) { return x.placement_idx == y.placement_idx && x.hidden == y.hidden; });
    };
    frame.piece_mode_bit = kModeBitConquest;
    for (int i = 0; i < 20; ++i) {
        smash(60);
        pass(1);
    }
    CHECK(looks.Connect("127.0.0.1", kPort, "Second", &err), "The second player cannot join");
    for (int i = 0; i < 100 && !looks.IsConnected(); ++i) pass(1);
    pass(90);
    CHECK(frame.piece_masks.size() > 700u && same_holes(mine) && same_holes(theirs), "What was broken before is not broken for everybody");
    for (int i = 0; i < 10; ++i) {
        smash(150); // six charges at once in a room full of things
        pass(1);
    }
    pass(10);
    CHECK(same_holes(mine) && same_holes(theirs), "What has just been blown up is not in pieces for everybody");

    // 1. The HUD, the people and their marks
    CHECK(seen_all, "The world does not reach the one who plays");
    CHECK(plays.IsConnected() && looks.IsConnected() && plays.Plays() && !looks.Plays(), "One plays, the other looks on");
    // The sign for a bad connection: a server that falls silent for half a second, and speaks again
    CHECK(!plays.IsPoor() && !looks.IsPoor(), "A server on the same computer is said to be far away");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(plays.IsPoor() && looks.IsPoor(), "Nobody is told that the server is silent");
    pass(3);
    CHECK(!plays.IsPoor() && plays.IsConnected(), "The server speaks again, and the sign for a bad connection stays");
    CHECK(server.GetPlayingClient() == plays.GetClientId() && server.GetPlayingName() == "[A1c]First", "The server does not know who plays");
    CHECK(mine.hud.tc.active && theirs.hud.tc.active, "A joined player on a TC map needs TC's HUD");
    for (size_t k = 0u; k < kHudParts; ++k) {
        const HudPart part = static_cast<HudPart>(k);
        PlayerHudState want = frame.hud, got = mine.hud; // where friends are comes from the soldiers
        CHECK(want.tc.squad.size() == got.tc.squad.size() && want.tc.spawns.size() == got.tc.spawns.size(), "The squad or the places to deploy at did not arrive");
        CHECK(WriteHudPart(part, got, true) == WriteHudPart(part, want, true), "The HUD of the one who plays is not the server's");
    }
    CHECK(mine.hud.tc.kill_rows.size() == 2u && mine.hud.tc.kill_rows[0].passed && mine.hud.tc.kill_rows[0].by_you && !mine.hud.tc.kill_rows[1].passed, "Which kills have left the list does not arrive");
    CHECK(mine.hud.tc.remote == TcRemoteView::EodBot && mine.hud.tc.remote_state.near01 == 1.0f && mine.hud.tc.launcher_under_gun, "The one who plays has the wrong crosshair or picture of the robot");
    CHECK(mine.soldier_ids == frame.soldier_ids && theirs.soldier_ids == frame.soldier_ids, "Who is not to be seen has to stay away, the others keep their numbers");
    CHECK(distance(mine.soldiers[3].pos, frame.soldiers[3].pos) < 0.1f && mine.soldier_iff_flags == frame.soldier_iff_flags, "Marks or places of soldiers are mixed up");
    CHECK(theirs.hud.tc.side == frame.hud.tc.side, "Who looks on sees friend and foe as the one who plays, on their side");
    CHECK(theirs.hud.tc.squad.empty() && !theirs.hud.tc.kill_card.active && theirs.hud.tc.score_rows.size() == frame.hud.tc.score_rows.size(),
          "Who only looks on gets the match, not the other one's squad and card");
    // NETWORK SMOOTHING FACTOR: without any the others are where the server has them, with it they get there softly
    plays.SetSmoothing(0.0f);
    pass(3);
    frame.soldiers[3].pos.x += 1.5f;
    pass(2);
    CHECK(distance(mine.soldiers[3].pos, frame.soldiers[3].pos) < 0.05f && distance(theirs.soldiers[3].pos, frame.soldiers[3].pos) > 0.3f, "The smoothing of a joined match cannot be chosen");
    frame.soldiers[3].pos.x -= 1.5f;
    plays.SetSmoothing(1.0f);
    pass(10);
    CHECK(plays.Away(), "Nobody has been deployed yet");
    frame.hud.tc.spot_denied = true;
    uint32_t denied = 0u;
    for (int i = 0; i < 20; ++i) {
        pass(1);
        denied += mine.hud.tc.spot_denied ? 1u : 0u;
    }
    CHECK(denied == 1u, "Spotting that was refused is told once");

    // 2. In Squad Deathmatch there are four sides to deploy on, and two uniforms for them
    for (uint8_t side = 1u; side <= kMaxSides; ++side) {
        DeployRequest to;
        to.team = side;
        plays.SendDeploy(to);
        bool told = false;
        for (int i = 0; i < 300 && !told; ++i) {
            deploys.clear();
            pass(1);
            told = std::any_of(deploys.begin(), deploys.end(), [side](const ClientDeployEvent& e) { return e.request.team == side; });
        }
        CHECK(told, "The squad somebody has chosen does not reach the server");
    }
    //    A wish to deploy comes again until it has come true, with everything that was chosen
    DeployRequest wish;
    wish.team = 2;
    wish.kit = KitId::Sniper;
    wish.spy = true;
    wish.spawn_kind = static_cast<uint8_t>(TcSpawnKind::Beacon);
    wish.spawn_ref = 12;
    wish.loadout.SetTcRules(true);
    deploys.clear();
    plays.SendDeploy(wish);
    looks.SendDeploy(wish);
    const uint64_t begun = net::detail::NowUs();
    while (net::detail::NowUs() - begun < 700000u) pass(1);
    CHECK(deploys.size() >= 4u && plays.DeployWaits(), "A wish to deploy that has not come true yet has to come again");
    for (const ClientDeployEvent& e : deploys) {
        CHECK(e.client_id == plays.GetClientId(), "Who only looks on cannot deploy");
        CHECK(e.request.spy && e.request.spawn_ref == 12 && e.request.spawn_kind == wish.spawn_kind && e.request.team == 2 && e.request.kit == KitId::Sniper,
              "Spy or deploy point is lost on the way");
    }
    server.Deployed(deploys.back());
    away = false;
    frame.hud.player_alive = true;
    frame.hud.tc.life = TcLifeState::Alive;
    frame.own_body.own_eyes = frame.own_body.walks = true;
    frame.own_body.ahead = frame.own_body.back = frame.own_body.side = 4.0f;
    pass(30);
    deploys.clear();
    CHECK(!plays.DeployWaits() && !plays.Away() && mine.hud.player_alive, "The player does not learn that they are deployed");
    const uint64_t after = net::detail::NowUs();
    while (net::detail::NowUs() - after < 300000u) pass(1);
    CHECK(deploys.empty(), "A wish that has come true comes again");
    //    DEPLOY pressed twice: the second wish cannot come true for somebody on the field
    plays.SendDeploy(wish);
    pass(30);
    CHECK(!plays.DeployWaits(), "Somebody on the field still waits to get there");
    //    Nor does one outlive its round
    away = true;
    frame.hud.player_alive = false;
    frame.hud.round_over = true;
    pass(30);
    plays.SendDeploy(wish);
    pass(30);
    CHECK(!plays.DeployWaits(), "A wish of the last round goes on in the next one");
    away = false;
    frame.hud.player_alive = true;
    frame.hud.round_over = false;
    pass(30);
    deploys.clear();

    // 3. What is asked for once is asked for once, however many packets tell of it
    const auto ask = [&](const PlayerInputState& first, int times) {
        inputs.clear();
        PlayerInputState in = first;
        for (int i = 0; i < times; ++i) {
            plays.SendInput(in, {}, 0.0f, 0.0f);
            in = {};
            std::this_thread::sleep_for(std::chrono::milliseconds(17));
            pass(1);
        }
    };
    PlayerInputState in;
    in.tc_squad_op = 1u;
    in.tc_squad_id = 6u;
    in.tc_call = 3u;
    in.requested_order = SquadOrderType::DefendFlag;
    in.tc_give_up = true;
    for (int again = 0; again < 2; ++again) { // to join a squad, then to close the own one
        in.tc_squad_op = again == 0 ? uint8_t{ 1u } : uint8_t{ 4u };
        ask(in, 12);
        uint32_t squad = 0u, calls = 0u, orders = 0u, up = 0u;
        for (const ClientInputPacket& p : inputs) {
            squad += p.input.tc_squad_op == in.tc_squad_op && p.input.tc_squad_id == 6u ? 1u : 0u;
            calls += p.input.tc_call == 3u ? 1u : 0u;
            orders += p.input.requested_order == SquadOrderType::DefendFlag ? 1u : 0u;
            up += p.input.tc_give_up ? 1u : 0u;
        }
        CHECK(squad == 1u && calls == 1u && orders == 1u && up == 1u, "Something a player asked for arrives never or more than once");
    }
    in = {};
    in.tc_side = 2u;
    in.tc_watch = 4;
    in.tc_to_spy = 2u;
    for (int i = 0; i < 6; ++i) { plays.SendInput(in, {}, 0.0f, 0.0f); std::this_thread::sleep_for(std::chrono::milliseconds(17)); pass(1); }
    CHECK(!inputs.empty() && inputs.back().input.tc_side == 2u && inputs.back().input.tc_watch == 4 && inputs.back().input.tc_to_spy == 2u, "The side chosen on the deploy screen or whom one watches is lost");

    // 4. Turning and walking show at once, and the server's word counts in the end
    in = {};
    in.mouse_dx = 100.0f;
    in.mouse_sens = 0.002f;
    const float yaw_was = mine.hud.yaw;
    plays.SendInput(in, {}, 0.0f, 0.0f);
    plays.Poll(1.0f / 60.0f, mine, &level);
    CHECK(std::fabs(wrap_angle(mine.hud.yaw - yaw_was) - 0.2f) < 0.06f, "Turning does not show at once");
    frame.own_body.yaw = yaw_was + 0.2f;
    pass(60);
    CHECK(std::fabs(wrap_angle(mine.hud.yaw - frame.own_body.yaw)) < 0.02f, "The aim does not come to where the server has it");
    frame.own_body.feet = { 3.0f, 5.0f, 9.0f };
    frame.camera_pos = frame.own_body.feet + Vec3{ 0.0f, 1.7f, 0.0f };
    pass(60);
    CHECK(distance(mine.hud.pos, frame.own_body.feet) < 0.1f && distance(mine.camera_pos, frame.camera_pos) < 0.15f, "The player does not stand where the server has them");

    // 5. Others who send packets with the server's look are not heard, nor those of another version
    Stranger x;
    CHECK(x.Open(kPort), "No socket for the stranger");
    PktConnectReq hello{};
    hello.client_nonce = 99u;
    std::memcpy(hello.player_name, "Old", 4u);
    x.Send(PacketType::PKT_CONNECT_REQ, hello, static_cast<uint16_t>(kProtocolVersion - 1u));
    pass(4);
    Packet got;
    sockaddr_in from{};
    bool told = false;
    while (x.Get(got, from)) {
        PacketHeader h{};
        PktConnectAck a{};
        if (got.size() != sizeof(h) + sizeof(a)) continue;
        std::memcpy(&h, got.data(), sizeof(h));
        std::memcpy(&a, got.data() + sizeof(h), sizeof(a));
        told = h.version == kProtocolVersion - 1u && h.type == static_cast<uint8_t>(PacketType::PKT_CONNECT_ACK) && a.accepted == 0u && a.client_nonce == 99u && a.reject_reason[0] != '\0';
    }
    CHECK(told && server.GetClientCount() == 2u, "Another version of the game has to be told so");

    // 6. A stranger who has joined sends whatever they like; the match goes on
    x.Send(PacketType::PKT_CONNECT_REQ, hello);
    pass(4);
    std::vector<Packet> heard; // what the server sends of the match, for the client's turn
    const auto listen = [&] {
        while (x.Get(got, from)) if (got.size() > 6u && got[6] >= static_cast<uint8_t>(PacketType::PKT_WORLD_HEADER) && heard.size() < 4000u) heard.push_back(got);
    };
    CHECK(server.GetClientCount() == 3u, "The stranger did not get in");
    frame.hud.tc.round_end.active = true;
    frame.vehicles.resize(3u);
    frame.tracers.resize(20u);
    frame.particles.resize(20u);
    frame.control_points.resize(5u);
    frame.sequence_times.assign(4u, 1.0f);
    for (int i = 0; i < 40; ++i) {
        frame.hud.tc.kill_streak = static_cast<int32_t>(i);
        pass(1);
        listen();
    }
    std::vector<Packet> said;
    PktClientInput walk{};
    walk.mouse_sens = 0.002f;
    walk.move_forward = 1.0f;
    PktDeployTc go{};
    go.base.deploy_seq = 5u;
    go.base.team = 1u;
    PktChatMsg chat{};
    said.push_back(Stranger::Make(PacketType::PKT_CLIENT_INPUT, &walk, sizeof(walk), 3u));
    said.push_back(Stranger::Make(PacketType::PKT_DEPLOY_REQ, &go, sizeof(go), 3u));
    said.push_back(Stranger::Make(PacketType::PKT_CONNECT_REQ, &hello, sizeof(hello), 3u));
    said.push_back(Stranger::Make(PacketType::PKT_HEARTBEAT, &walk, 12u, 3u));
    said.push_back(Stranger::Make(PacketType::PKT_CHAT_MSG, reinterpret_cast<const uint8_t*>(&chat) + sizeof(PacketHeader), sizeof(chat) - sizeof(PacketHeader), 3u));
    for (uint32_t i = 0u; i < 120000u; ++i) {
        const Packet& p = said[rng() % said.size()];
        Packet bad = Spoil(p, said[rng() % said.size()], rng);
        if (rng() % 4u != 0u && bad.size() >= sizeof(PacketHeader)) { // most of them with a head that passes
            std::memcpy(bad.data(), p.data(), sizeof(PacketHeader));
            const uint16_t n = static_cast<uint16_t>(bad.size() - sizeof(PacketHeader));
            std::memcpy(bad.data() + offsetof(PacketHeader, payload_size), &n, sizeof(n));
        }
        x.Send(bad);
        if (i % 60u == 0u) {
            ClientInputPacket out;
            bool has = false;
            deploys.clear();
            server.Poll(1.0f / 60.0f, &deploys, &out, &has);
            const PlayerInputState& q = out.input;
            CHECK(!has || (std::isfinite(q.mouse_dx) && std::isfinite(q.mouse_dy) && std::fabs(q.move_forward) <= 1.0f && std::fabs(q.move_right) <= 1.0f), "Input that cannot be reaches the match");
            CHECK(deploys.empty(), "A stranger who only looks on has deployed somebody");
        }
        if (i % 6000u == 0u) {
            pass(1);
            listen();
        }
    }
    pass(120);
    CHECK(server.GetClientCount() <= 4u && plays.IsConnected() && plays.Plays() && server.GetPlayingClient() == plays.GetClientId(), "The match did not survive a stranger's packets");
    CHECK(mine.soldier_ids == frame.soldier_ids && FiniteFrame(mine), "The one who plays does not see the match any more after a stranger's packets");

    // 7. When the first one leaves, the next one plays
    plays.Disconnect();
    away = true;
    pass(60);
    CHECK(server.GetPlayingClient() == looks.GetClientId() && looks.Plays() && looks.Away() && theirs.hud.tc.squad.size() == frame.hud.tc.squad.size(), "The next in line does not get the soldier");
    looks.Disconnect();
    server.Stop();

    // 8. A server that says no, and one that sends whatever it likes
    Stranger host;
    CHECK(host.sock.Open(static_cast<uint16_t>(kPort + 4u), false, false, &err, true), "No socket for the false server");
    NetClient guest;
    CHECK(guest.Init(&err), "The guest cannot start");
    const auto answer = [&](bool in_please) {
        for (int i = 0; i < 100; ++i) {
            guest.Poll(1.0f / 60.0f, mine, &level);
            while (host.Get(got, from)) {
                host.to = from;
                PacketHeader h{};
                PktConnectReq r{};
                if (got.size() < sizeof(h) + sizeof(r)) continue;
                std::memcpy(&h, got.data(), sizeof(h));
                if (h.type != static_cast<uint8_t>(PacketType::PKT_CONNECT_REQ)) continue;
                std::memcpy(&r, got.data() + sizeof(h), sizeof(r));
                PktConnectAck a{};
                a.client_nonce = r.client_nonce;
                a.accepted = in_please ? 1u : 0u;
                a.assigned_client_id = 3u;
                std::memcpy(a.mod_name, "TC", 4u);
                std::memcpy(a.map_name, "MP_Subway", 10u);
                std::memcpy(a.reject_reason, "Server full", 12u);
                host.Send(PacketType::PKT_CONNECT_ACK, a);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (!guest.IsConnecting()) return;
        }
    };
    CHECK(guest.Connect("127.0.0.1", static_cast<uint16_t>(kPort + 4u), "Guest", &err), "The guest cannot knock");
    answer(false);
    CHECK(!guest.IsConnected() && guest.GetRefusal() == "Server full", "Why the server says no does not reach the player");
    CHECK(guest.Connect("127.0.0.1", static_cast<uint16_t>(kPort + 4u), "Guest", &err), "The guest cannot knock again");
    answer(true);
    CHECK(guest.IsConnected() && guest.GetRefusal().empty(), "The guest did not get in");
    CHECK(heard.size() > 200u, "Too few packets to play with");
    uint32_t kinds = 0u;
    for (const Packet& p : heard) if (p.size() > 6u && p[6] < 32u) kinds |= 1u << p[6];
    for (const uint32_t type : { 7u, 8u, 10u, 21u, 22u, 23u, 24u }) CHECK((kinds >> type & 1u) != 0u, "One of the server's packets is missing in this test");
    x.sock.Close();
    CHECK(x.Open(kPort), "No socket for the other stranger");
    uint32_t sent = 0u, shown = 0u;
    for (uint32_t i = 0u; i < 200000u; ++i) {
        const Packet& p = heard[rng() % heard.size()];
        Packet bad = rng() % 5u == 0u ? p : Spoil(p, heard[rng() % heard.size()], rng);
        if (bad.size() >= sizeof(PacketHeader) && rng() % 5u != 0u) {
            std::memcpy(bad.data(), p.data(), sizeof(PacketHeader));
            const uint16_t n = static_cast<uint16_t>(bad.size() - sizeof(PacketHeader));
            std::memcpy(bad.data() + offsetof(PacketHeader, payload_size), &n, sizeof(n));
            if (rng() % 3u == 0u && bad.size() >= sizeof(PacketHeader) + 4u) { // newer than all before, so that it is looked at
                const uint32_t late = 1000u + i;
                std::memcpy(bad.data() + sizeof(PacketHeader), &late, sizeof(late));
            }
        }
        if (bad.size() > 6u && (bad[6] == static_cast<uint8_t>(PacketType::PKT_DISCONNECT) || bad[6] == static_cast<uint8_t>(PacketType::PKT_CONNECT_ACK))) continue;
        host.Send(bad);
        ++sent;
        if (i % 50u != 0u) continue;
        PlayerInputState move;
        move.move_forward = 1.0f;
        move.mouse_dx = static_cast<float>(rng() % 90u);
        guest.SendInput(move, {}, 0.0f, 0.0f);
        if (guest.Poll(1.0f / 60.0f, mine, &level)) {
            ++shown;
            CHECK(FiniteFrame(mine), "A spoiled packet has brought something into the picture that cannot be");
            CHECK(mine.hud.kit < KitId::Count && mine.hud.weapon_idx < 5u && mine.hud.player_team <= 4u && mine.hud.tc.score_rows.size() <= 128u && mine.deployed_gadgets.size() <= 512u,
                  "A spoiled packet has brought a number that is out of its range");
        }
        while (host.Get(got, from)) {}
    }
    CHECK(guest.IsConnected() && shown > 1000u, ("The guest was thrown out or saw nothing: " + std::to_string(guest.IsConnected()) + ", " + std::to_string(shown) + " pictures").c_str());
    guest.Disconnect();
    std::printf("[PASS] TC joined: HUD, people by their numbers, deploying, asking, looking on, the next in line, refusals; 120000 spoiled packets at the server, %u at a client (%u pictures)\n", sent, shown);
    return 0;
}

} // namespace
