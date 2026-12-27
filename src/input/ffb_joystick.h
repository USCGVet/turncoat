#pragma once

#include "../core/types.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::input {

// ============================================================================
// Pure Testable Stick Curve, Throttle, POV Hat & FFB Math Helpers
// ============================================================================

// Applies deadzone + smooth non-linear flight-stick precision curve:
//   0.65 * v + 0.35 * v^3
float apply_stick_curve(float raw_norm, float deadzone);

// Normalizes a DirectInput throttle slider / axis value into [0.0, 1.0].
// Standard flight sticks (including SideWinder FF2) report minimum value at
// full forward throttle, so inverted=true maps range_min -> 1.0, range_max -> 0.0.
float normalize_throttle(int32_t raw_val, int32_t range_min, int32_t range_max, bool inverted = true);

// Decodes a DirectInput POV hat angle (in hundredths of a degree, 0xFFFF = centered)
// into normalized cockpit look components: yaw (-1 left .. +1 right), pitch (-1 down .. +1 up).
void decode_pov_hat(uint32_t pov_hundredths_deg, float& out_yaw, float& out_pitch);

// Clamps and scales a normalized FFB gain [0..1] by user strength [0..1] into [0..max_coeff].
int32_t compute_ffb_coeff(float gain_01, float strength_01, int32_t max_coeff);

// Converts a periodic buffet frequency (Hz, clamped to [4..60]) to DirectInput period in microseconds.
uint32_t compute_ffb_period_us(float freq_hz);

// ============================================================================
// Read-Only DirectInput 8 Controller Enumeration
// ============================================================================

struct DetectedJoystickInfo {
    std::string product_name;
    std::string instance_name;
    bool supports_ffb = false;
    uint32_t num_axes = 0;
    uint32_t num_buttons = 0;
    uint32_t num_povs = 0;
};

// Enumerates all attached DirectInput 8 game controllers without acquiring exclusively
// or energizing any force-feedback motors. Safe for unit tests and diagnostics.
std::vector<DetectedJoystickInfo> EnumerateAttachedJoysticks();

// ============================================================================
// Native DirectInput 8 Flight Stick + HID-PID Force Feedback Controller
// Tuned for Microsoft SideWinder Force Feedback 2 (HID\VID_045E&PID_001B)
// ============================================================================

struct StickSample {
    bool connected = false;
    bool ffb_active = false;
    float roll = 0.0f;           // -1 left .. +1 right
    float pitch = 0.0f;          // -1 nose down (push) .. +1 nose up (pull)
    float yaw = 0.0f;            // -1 twist left .. +1 twist right
    float throttle = 0.5f;       // 0 idle .. 1 full throttle/collective
    bool throttle_valid = false;
    float hat_yaw = 0.0f;        // -1..+1 POV hat look yaw
    float hat_pitch = 0.0f;      // -1..+1 POV hat look pitch
    uint32_t buttons_down = 0;
    uint32_t buttons_pressed = 0; // rising-edge bitmask for current frame
};

class FfbJoystick {
public:
    FfbJoystick();
    ~FfbJoystick();

    FfbJoystick(const FfbJoystick&) = delete;
    FfbJoystick& operator=(const FfbJoystick&) = delete;

    // Initializes DirectInput 8, prefers Force Feedback controllers (e.g. SideWinder FF2),
    // configures axis ranges, and creates 2-axis HID-PID effects when enable_ffb is true.
    bool Init(void* hwnd, bool enable_ffb = true);
    void Shutdown();

    // Call from WM_ACTIVATE so FFB re-acquires cleanly on focus regain and stops on Alt-Tab.
    void OnWindowActivate(bool active);

    bool IsConnected() const;
    bool HasForceFeedback() const;
    bool SupportsForceFeedback() const;
    const std::string& GetDeviceName() const;

    // Polls current axes, throttle, POV hat, and button edges.
    // Automatically re-acquires on DIERR_INPUTLOST / DIERR_NOTACQUIRED.
    bool Poll(float deadzone, bool invert_pitch, StickSample& out_sample);

    // Maps StickSample axes and buttons into PlayerInputState.
    void ApplyToInput(const StickSample& sample, PlayerInputState& input) const;

    // Updates hardware Spring, Damper, Sine Buffet/Recoil, and ConstantForce Jolt effects.
    // Throttled to ~30 Hz to keep SideWinder FF2 USB HID-PID silky smooth.
    void UpdateForceFeedback(const ForceFeedbackState& ffb, float strength_01, float dt_sec);

    // Immediately stops all active hardware FFB effects.
    void StopAllEffects();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ============================================================================
// Sprint 40: Near-Instant Bidirectional Flight Stick <-> Mouse/Keyboard Arbiter
// - Tracks actual axis & throttle deltas (never locks out on a parked throttle!)
// - Accumulates smooth 144 FPS mouse motion (ignores 1-5px FFB desk jitter,
//   swaps to Mouse/KB in ~0.08-0.12s on deliberate mouse/WASD/click input)
// - Swaps back to Flight Stick in 0ms on deliberate stick/throttle/button/POV input
// - Preserves stick mode when tapping utility keys (Shift turbo, C/V/X/E/F1/F2)
// ============================================================================
struct InputModeArbiter {
    bool stick_mode = false;
    bool prev_in_aircraft = false;
    bool prev_sample_init = false;
    float prev_roll = 0.0f;
    float prev_pitch = 0.0f;
    float prev_yaw = 0.0f;
    float prev_throttle = 0.5f;
    float rest_roll = 0.0f;
    float rest_pitch = 0.0f;
    float rest_yaw = 0.0f;
    float stick_idle_timer = 0.0f;
    float stick_still_timer = 0.0f;
    float throttle_move_accum = 0.0f;
    float mouse_vec_x = 0.0f;
    float mouse_vec_y = 0.0f;

    void Reset();

    // Returns true if stick_mode changed on this frame.
    bool Update(
        float dt_sec,
        bool in_aircraft,
        bool stick_connected,
        bool stick_enabled,
        const StickSample& sample,
        const PlayerInputState& mkb_input);
};

} // namespace turncoat::input
