#pragma once

// TC maps on a server: everybody who joins gets a soldier of their own. This stands between the network, which knows clients,
// and the match, which knows people by their numbers.

#include "../core/tc_deeds.h"
#include "../core/tc_round_report.h"
#include "../core/engine_interfaces.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::server {

class People {
public:
    // The match has been set up anew: everybody gets another place in it
    void Anew() {
        for (const std::unique_ptr<One>& o : list_) o->who = sim::kNobodyInMatch;
    }

    // Before the tick: who has come and who has gone, who wants on to the field and what everybody presses
    void Before(net::NetServer& net, sim::WarSimulation& war, const std::vector<net::ClientDeployEvent>& deploys, float dt) {
        news_.clear();
        const std::vector<net::NetGuest> there = net.GetClients();
        std::erase_if(list_, [&](const std::unique_ptr<One>& o) {
            if (std::any_of(there.begin(), there.end(), [&](const net::NetGuest& g) { return g.client_id == o->client; })) return false;
            if (o->who != sim::kNobodyInMatch) war.RemovePerson(o->who);
            news_.push_back(o->name + " has left");
            return true;
        });
        for (const net::NetGuest& g : there) {
            One* o = Find(g.client_id);
            if (o == nullptr) {
                o = list_.emplace_back(std::make_unique<One>()).get();
                o->client = g.client_id;
                o->name = g.name;
                news_.push_back(o->name + " has joined");
            }
            if (o->who == sim::kNobodyInMatch) o->who = war.AddPerson(0u, g.name); // as long as every place is taken they look on
        }
        for (const net::ClientDeployEvent& ev : deploys) {
            const One* const o = Find(ev.client_id);
            if (o == nullptr || !war.DeployPerson(o->who, ev.request)) continue; // they go on asking
            if (stands_) {
                const size_t nth = static_cast<size_t>(std::find_if(list_.begin(), list_.end(), [&](const std::unique_ptr<One>& k) { return k.get() == o; }) - list_.begin());
                const Vec3 ahead{ std::sin(yaw_), 0.0f, std::cos(yaw_) }, right{ ahead.z, 0.0f, -ahead.x };
                const bool faces = nth % 2u != 0u;
                war.PlacePerson(o->who, at_ + ahead * (faces ? 4.0f : 0.0f) + right * (1.5f * static_cast<float>(nth / 2u)), faces ? yaw_ + kPi : yaw_, 0.0f);
            }
            net.Deployed(ev);
            news_.push_back(o->name + " is on the field for side " + std::to_string(war.SideOfPerson(o->who)));
        }
        for (const net::NetSaid& s : net.TakeSaid()) if (const One* const o = Find(s.client_id); o != nullptr && o->who != sim::kNobodyInMatch) war.PersonSays(o->who, s.channel, s.text);
        net.TakeInputs(dt, inputs_);
        for (const net::ClientInputPacket& in : inputs_) {
            const One* const o = Find(in.client_id);
            if (o == nullptr) continue;
            war.SetPersonInput(o->who, in.input);
            war.SetRankOf(o->who, in.rank);
        }
    }

    // After BuildRenderFrame: everybody gets to see it with their own eyes, and to know what they have done for the career they keep
    void Show(net::NetServer& net, sim::WarSimulation& war, const RenderFrameData& all, uint32_t tick) {
        shown_.clear();
        for (const std::unique_ptr<One>& o : list_) {
            if (o->who == sim::kNobodyInMatch) continue;
            war.BuildPersonFrame(o->who, all, o->own);
            net::NetPerson p;
            p.client_id = o->client;
            p.who = o->who;
            p.team = war.SideOfPerson(o->who);
            p.squad = o->own.hud.tc.squad_id;
            p.away = war.PersonIsAway(o->who);
            p.own = &o->own;
            war.TakeDeeds(o->who, o->deeds);
            p.deeds = &o->deeds;
            o->report = {};
            if (war.TakeReportOf(o->who, o->report, kPeopleInReport)) p.report = &o->report;
            shown_.push_back(p);
        }
        net.BroadcastSnapshot(all, tick, shown_);
    }

    // For tests and pictures: whoever comes on to the field stands there, every second one before the one ahead of them, face to face
    void StandAt(const Vec3& at, float yaw) {
        stands_ = true;
        at_ = at;
        yaw_ = yaw;
    }

    // Their number in the match, sim::kNobodyInMatch: they look on
    uint32_t NumberOf(uint16_t client) const {
        const One* const o = Find(client);
        return o != nullptr ? o->who : sim::kNobodyInMatch;
    }
    // What the last Before has changed, for the server's own window
    const std::vector<std::string>& News() const { return news_; }
    size_t Playing() const {
        return static_cast<size_t>(std::count_if(list_.begin(), list_.end(), [](const std::unique_ptr<One>& o) { return o->who != sim::kNobodyInMatch; }));
    }

private:
    struct One {
        uint16_t client = 0u;
        uint32_t who = sim::kNobodyInMatch;
        std::string name;
        RenderFrameData own;
        std::vector<TcDeed> deeds;
        TcRoundReport report;
    };
    One* Find(uint16_t client) const {
        for (const std::unique_ptr<One>& o : list_) if (o->client == client) return o.get();
        return nullptr;
    }

    std::vector<std::unique_ptr<One>> list_; // in the order in which they came
    std::vector<net::ClientInputPacket> inputs_;
    std::vector<net::NetPerson> shown_;
    std::vector<std::string> news_;
    bool stands_ = false;
    Vec3 at_{};
    float yaw_ = 0.0f;
};

} // namespace turncoat::server
