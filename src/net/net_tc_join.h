#pragma once

// TC maps: the player of a server's match on their own computer. What they do with mouse and keys shows at once, and the
// server's word on it is taken over without a jump. Everything here comes from the packets NetClient hands on.

#include "net_tc_events.h"
#include "net_tc_looks.h"

#include "../core/tc_friend_marks.h"
#include "../core/solid_people.h"
#include "../sim/static_collider.h"

#include <array>
#include <utility>
#include <vector>

namespace turncoat::net {

class TcJoin {
public:
    // Packets. Whatever is wrong with them or too late is thrown away.
    void OwnState(const uint8_t* bytes, size_t n, bool plays, PlayerHudState& hud);
    void HudPacket(const uint8_t* bytes, size_t n, PlayerHudState& hud);
    void Marks(const uint8_t* bytes, size_t n) { ReadPeopleMarks(bytes, n, marks_); }
    // What everybody holds and does, and the guns that lie about
    void Looks(const uint8_t* bytes, size_t n) { looks_.Take(bytes, n); }
    SoldierLook LookOf(uint32_t who) const { return looks_.Of(who); }
    void LyingGuns(std::vector<LyingGun>& out) const { looks_.Guns(out); }
    // A soldier in the uniform that goes with what they are to the player: the own one for a friend, else the other one
    SoldierInstance Seen(size_t who, SoldierInstance s) const {
        if (who < marks_.size() && (marks_[who] & 0x10u) != 0u) s.team_and_flags ^= 3u;
        return s;
    }
    void Events(const uint8_t* bytes, size_t n) { events_.Take(bytes, n); }

    bool Told() const { return heard_n_ > 0u; }
    bool Plays() const { return Told() && plays_; }
    bool Away() const { return !Told() || Newest().away; }
    uint32_t Deployed() const { return Told() ? Newest().deployed : 0u; }
    int32_t Who() const { return Told() ? Newest().who : -1; } // the soldier in whose place they see the match
    bool OwnEyes() const { return Plays() && Newest().body.own_eyes; }
    bool Walks() const { return OwnEyes() && Newest().body.walks; }
    bool Rides() const { return Told() && Newest().body.rides; }
    double Clock() const { return clock_; } // the time of the match in the picture
    float Look() const { return Told() ? Newest().body.look : 1.0f; }

    // What the player does counts at once, until the server has done it too
    void Turn(float yaw, float pitch);
    void Walk(float ahead, float right, bool sprint, float dt, const sim::StaticCollider& walls, const TerrainData& terrain, const std::vector<SoldierInstance>& people,
              uint32_t team);
    void Sent(uint32_t input_seq);
    void Shake(const Vec3& by) { shake_ = by; } // of the view, by explosions close by

    // On to the next picture
    void Step(float dt);
    void Camera(RenderFrameData& f, float aspect) const;
    // The marks on soldiers, over their heads and on the maps, once f.soldiers and the camera are those of this picture
    void People(RenderFrameData& f, const sim::StaticCollider& walls, float dt);
    // What has happened since the last picture, each thing once, and what flies
    void Happenings(RenderFrameData& f) { events_.Show(f, clock_); }
    // [Q] once too often: once for every time
    bool TakeDenied() { return std::exchange(denied_, false); }

    // What the player holds and does, for RenderFrameData::own_hands
    TcOwnHands Hands() const;

    // In a vehicle: the turret goes with their eyes, and so does what its weapon points at
    void OwnRide(RenderFrameData& f, const LoadedLevel* level) const;

    const Vec3& Feet() const { return feet_; }
    float Yaw() const { return yaw_; }
    float Pitch() const { return pitch_; }

private:
    struct Done { uint32_t seq = 0u; float yaw = 0.0f, pitch = 0.0f; };
    struct Way { int64_t seq = -1; double at = 0.0; Vec3 walked{}; }; // how far they had got when a packet went out

    const NetOwnHead& Newest() const { return heard_[heard_n_ - 1u]; }
    Done StillOut() const; // everything the server has not done yet
    Vec3 WalkedBy(double at) const;
    void Here();           // the next step is the first from the place where they are now
    void Turret(float dt);

    HudPartsIn parts_;
    TcEventsIn events_;
    std::vector<uint8_t> marks_;                // RenderFrameData::soldier_iff_flags by the soldiers' numbers
    LooksIn looks_;
    std::vector<float> spotted_since_, spotted_last_; // s of clock_all_
    TcFriendMarks friend_marks_;
    uint32_t pictures_ = 0u;
    std::array<float, kMaxVehicles> wheel_spotted_{}; // since when the player's side knows where that vehicle is, 0 = it does not
    std::array<NetOwnHead, 8> heard_{};         // the last few, oldest first
    uint32_t heard_n_ = 0u;
    bool plays_ = false, denied_ = false;
    double clock_ = 0.0;                        // time of the match in the picture, a little behind the newest state
    float apart_ = 1.0f / 60.0f;                // s between two states
    double clock_all_ = 0.0;
    NetOwnHead seen_;                           // the state at clock_, between two of those heard

    std::array<Done, 64> out_{};                // sent, not confirmed yet, oldest first
    uint32_t out_n_ = 0u;
    Done now_;                                  // since the last packet
    std::array<Way, 64> way_{};
    uint32_t way_n_ = 0u;
    Vec3 walked_{};                             // all their steps on this computer, one after the other
    double ahead_ = 0.0;                        // clock_all_ when they took the step that the match takes at its time 0
    bool in_step_ = false;                      // ahead_ is known
    bool mine_ = false;                         // the view was the player's own in the last picture
    Vec3 feet_{}, slip_{}, vel_{}, shake_{};
    float yaw_ = 0.0f, pitch_ = 0.0f;
    float turret_yaw_ = 0.0f, turret_pitch_ = 0.0f; // of the vehicle they sit in, as far as it is theirs
    bool turret_ = false;
    float spread_ = -1.0f;
    PeopleAround around_;
    float pace_ = 0.0f;                         // m/s they got ahead with the last step
    Vec2 keys_{};                               // which way they want to go: right, ahead
};

} // namespace turncoat::net
