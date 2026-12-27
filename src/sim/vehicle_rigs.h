#pragma once
// What turns on TC's vehicles: wheels, tracks, springs, turrets, rotors, flaps and landing gear, as their documents name them
// (TcWheelRig). It works on the picture alone, on where a vehicle was and where it is now, and so does the same at home
// and for people who have joined a server.

#include "../core/tc_wheels.h"
#include "../core/types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace turncoat::sim {

class VehicleRigs {
public:
    using Ground = std::function<float(const Vec3& at)>; // height of what lies under a place

    // Another level: its models
    void Begin(const LoadedLevel& level);

    // Gives every vehicle of the picture that plays by TC's rules its bones. `specs` are what VehicleRenderState::tc_no counts.
    void Turn(RenderFrameData& frame, const std::vector<TcWheelSpec>& specs, const Ground& ground);

    // A matrix for a thing at rest on a part of the vehicle: from its place on the model to where the part has taken it now,
    // still in the space of the vehicle's transform. Identity for a vehicle this has not turned.
    Mat4 Carried(size_t vehicle, int16_t joint) const;
    float Steering(size_t vehicle) const; // radians to the right, of the wheels in front

private:
    struct Model {
        std::vector<uint8_t> roles;    // VehicleBoneRole
        std::vector<Vec3> at;          // of every bone at rest
        std::array<float, 2> track_v{};
        Mat4 moved = Mat4::identity(); // from the places of the model to those of the mesh
        bool skinned = false, mirrored = false; // mirrored: the renderers turn its bones from TC's side of x to ours
    };
    struct Memory {
        bool known = false;
        int32_t body = -1;
        Mat4 was = Mat4::identity();
        float forward = 0.0f, turn = 0.0f, steer = 0.0f;   // m/s, rad/s, 1/m
        std::array<float, 3> lean{};                       // how fast it rolls, pitches and yaws, rad/s
        std::array<float, 2> slid{};                       // of the pictures of its tracks
        float engine = 0.0f;                               // of its rotors, turns a minute
        std::array<float, 2> rotor{};                      // radians: the one on top, the one behind
        float gear = 1.0f, hover = 0.0f;                   // 1: its legs are out, its nozzles point down
        bool wreck = false;
        std::vector<float> roll, lift;                     // of every roller
        std::vector<float> yaw, pitch;                     // of every joint
        std::vector<Mat4> body_was, turret_was;            // its bones in the last picture
        std::vector<Mat4> joints;                          // where each joint has gone, as a whole
    };

    void Drive(Memory& m, const TcWheelRig& rig, VehicleRenderState& v, float dt, float far_m, const Ground& ground);
    void Aim(Memory& m, const TcWheelRig& rig, const VehicleRenderState& v, int32_t turret);
    void Bones(const Memory& m, const TcWheelRig& rig, const Model& model, const VehicleRenderState& v, int32_t turret, bool on_turret, std::vector<Mat4>& out) const;

    std::unordered_map<int32_t, Model> models_; // by mesh
    std::vector<Memory> of_;
    std::vector<Mat4> bones_;
    float time_ = -1.0f;
};

} // namespace turncoat::sim
