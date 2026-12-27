#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif

#include "ffb_joystick.h"

#include <windows.h>
#include <dinput.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace turncoat::input {

// ============================================================================
// Pure Testable Helpers
// ============================================================================

float apply_stick_curve(float raw_norm, float deadzone) {
    float dz = clamp_val(deadzone, 0.0f, 0.45f);
    float clamped = clamp_val(raw_norm, -1.0f, 1.0f);
    float mag = std::fabs(clamped);
    if (mag <= dz) {
        return 0.0f;
    }
    float v = clamp_val((mag - dz) / (1.0f - dz), 0.0f, 1.0f);
    float curved = 0.65f * v + 0.35f * v * v * v;
    return (clamped < 0.0f) ? -curved : curved;
}

float normalize_throttle(int32_t raw_val, int32_t range_min, int32_t range_max, bool inverted) {
    if (range_max == range_min) {
        return 0.5f;
    }
    float t = static_cast<float>(raw_val - range_min) / static_cast<float>(range_max - range_min);
    t = clamp_val(t, 0.0f, 1.0f);
    return inverted ? (1.0f - t) : t;
}

void decode_pov_hat(uint32_t pov_hundredths_deg, float& out_yaw, float& out_pitch) {
    if ((pov_hundredths_deg & 0xFFFFu) == 0xFFFFu) {
        out_yaw = 0.0f;
        out_pitch = 0.0f;
        return;
    }
    float deg = static_cast<float>(pov_hundredths_deg % 36000u) * 0.01f;
    float rad = deg * (kPi / 180.0f);
    out_yaw = std::sin(rad);
    out_pitch = std::cos(rad);
    if (std::fabs(out_yaw) < 1e-4f) out_yaw = 0.0f;
    if (std::fabs(out_pitch) < 1e-4f) out_pitch = 0.0f;
}

int32_t compute_ffb_coeff(float gain_01, float strength_01, int32_t max_coeff) {
    float g = clamp_val(gain_01, 0.0f, 1.0f);
    float s = clamp_val(strength_01, 0.0f, 1.0f);
    int32_t m = clamp_val<int32_t>(max_coeff, 0, 10000);
    int32_t val = static_cast<int32_t>(std::lround(static_cast<double>(g) * static_cast<double>(s) * static_cast<double>(m)));
    return clamp_val<int32_t>(val, 0, 10000);
}

uint32_t compute_ffb_period_us(float freq_hz) {
    float f = clamp_val(freq_hz, 4.0f, 60.0f);
    return static_cast<uint32_t>(std::lround(1000000.0 / static_cast<double>(f)));
}

// ============================================================================
// DirectInput 8 Enumeration Helpers
// ============================================================================

namespace {

struct EnumCandidate {
    GUID instance_guid{};
    std::string product_name;
    std::string instance_name;
    bool supports_ffb = false;
};

struct EnumContext {
    std::vector<EnumCandidate> candidates;
    bool mark_ffb = false;
};

bool guids_equal(const GUID& a, const GUID& b) {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

BOOL CALLBACK enum_devices_cb(const DIDEVICEINSTANCEA* inst, VOID* user_ptr) {
    if (!inst || !user_ptr) return DIENUM_CONTINUE;
    auto* ctx = static_cast<EnumContext*>(user_ptr);
    for (auto& existing : ctx->candidates) {
        if (guids_equal(existing.instance_guid, inst->guidInstance)) {
            if (ctx->mark_ffb) existing.supports_ffb = true;
            return DIENUM_CONTINUE;
        }
    }
    EnumCandidate c;
    c.instance_guid = inst->guidInstance;
    c.product_name = inst->tszProductName;
    c.instance_name = inst->tszInstanceName;
    c.supports_ffb = ctx->mark_ffb;
    ctx->candidates.push_back(std::move(c));
    return DIENUM_CONTINUE;
}

struct AxisConfigContext {
    IDirectInputDevice8A* dev = nullptr;
    bool has_x = false;
    bool has_y = false;
    bool has_rz = false;
    bool has_z = false;
    bool has_slider0 = false;
    bool ffb_x = false;
    bool ffb_y = false;
    uint32_t ffb_actuator_count = 0;
};

void set_axis_range(IDirectInputDevice8A* dev, DWORD obj_id, LONG min_val, LONG max_val) {
    DIPROPRANGE pr{};
    pr.diph.dwSize = sizeof(DIPROPRANGE);
    pr.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    pr.diph.dwHow = DIPH_BYID;
    pr.diph.dwObj = obj_id;
    pr.lMin = min_val;
    pr.lMax = max_val;
    dev->SetProperty(DIPROP_RANGE, &pr.diph);
}

BOOL CALLBACK enum_objects_cb(const DIDEVICEOBJECTINSTANCEA* obj, VOID* user_ptr) {
    if (!obj || !user_ptr) return DIENUM_CONTINUE;
    auto* ctx = static_cast<AxisConfigContext*>(user_ptr);
    if ((obj->dwType & DIDFT_AXIS) != 0) {
        if (obj->guidType == GUID_XAxis) {
            set_axis_range(ctx->dev, obj->dwType, -1000, 1000);
            ctx->has_x = true;
            if ((obj->dwFlags & DIDOI_FFACTUATOR) != 0) {
                ctx->ffb_x = true;
                ++ctx->ffb_actuator_count;
            }
        } else if (obj->guidType == GUID_YAxis) {
            set_axis_range(ctx->dev, obj->dwType, -1000, 1000);
            ctx->has_y = true;
            if ((obj->dwFlags & DIDOI_FFACTUATOR) != 0) {
                ctx->ffb_y = true;
                ++ctx->ffb_actuator_count;
            }
        } else if (obj->guidType == GUID_RzAxis) {
            set_axis_range(ctx->dev, obj->dwType, -1000, 1000);
            ctx->has_rz = true;
        } else if (obj->guidType == GUID_Slider) {
            if (!ctx->has_slider0) {
                set_axis_range(ctx->dev, obj->dwType, 0, 1000);
                ctx->has_slider0 = true;
            }
        } else if (obj->guidType == GUID_ZAxis) {
            set_axis_range(ctx->dev, obj->dwType, 0, 1000);
            ctx->has_z = true;
        }
    }
    return DIENUM_CONTINUE;
}

void set_dword_prop(IDirectInputDevice8A* dev, REFGUID prop_guid, DWORD value) {
    DIPROPDWORD pd{};
    pd.diph.dwSize = sizeof(DIPROPDWORD);
    pd.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    pd.diph.dwHow = DIPH_DEVICE;
    pd.diph.dwObj = 0;
    pd.dwData = value;
    dev->SetProperty(prop_guid, &pd.diph);
}

template <typename T>
void safe_release(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

} // namespace

std::vector<DetectedJoystickInfo> EnumerateAttachedJoysticks() {
    std::vector<DetectedJoystickInfo> result;

    IDirectInput8A* di8 = nullptr;
    HRESULT hr = DirectInput8Create(
        GetModuleHandleA(nullptr),
        DIRECTINPUT_VERSION,
        IID_IDirectInput8A,
        reinterpret_cast<void**>(&di8),
        nullptr);
    if (FAILED(hr) || !di8) {
        return result;
    }

    EnumContext ctx;
    // First pass: identify hardware Force Feedback devices
    ctx.mark_ffb = true;
    di8->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_devices_cb, &ctx, DIEDFL_ATTACHEDONLY | DIEDFL_FORCEFEEDBACK);

    // Second pass: add any remaining non-FFB attached game controllers
    ctx.mark_ffb = false;
    di8->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_devices_cb, &ctx, DIEDFL_ATTACHEDONLY);

    for (const auto& c : ctx.candidates) {
        DetectedJoystickInfo info;
        info.product_name = c.product_name;
        info.instance_name = c.instance_name;
        info.supports_ffb = c.supports_ffb;

        IDirectInputDevice8A* dev = nullptr;
        if (SUCCEEDED(di8->CreateDevice(c.instance_guid, &dev, nullptr)) && dev) {
            DIDEVCAPS caps{};
            caps.dwSize = sizeof(DIDEVCAPS);
            if (SUCCEEDED(dev->GetCapabilities(&caps))) {
                info.num_axes = caps.dwAxes;
                info.num_buttons = caps.dwButtons;
                info.num_povs = caps.dwPOVs;
                if ((caps.dwFlags & DIDC_FORCEFEEDBACK) != 0) {
                    info.supports_ffb = true;
                }
            }
            dev->Release();
        }
        result.push_back(std::move(info));
    }

    di8->Release();
    return result;
}

// ============================================================================
// FfbJoystick Implementation
// ============================================================================

struct FfbJoystick::Impl {
    HWND hwnd = nullptr;
    IDirectInput8A* di8 = nullptr;
    IDirectInputDevice8A* device = nullptr;

    IDirectInputEffect* eff_spring = nullptr;
    IDirectInputEffect* eff_damper = nullptr;
    IDirectInputEffect* eff_sine = nullptr;
    IDirectInputEffect* eff_jolt = nullptr;

    std::string device_name;
    bool connected = false;
    bool ffb_enabled = false;
    bool ffb_capable = false;
    bool exclusive_mode = false;
    bool window_active = true;
    bool acquired = false;

    bool has_x = false;
    bool has_y = false;
    bool has_rz = false;
    bool has_z = false;
    bool has_slider0 = false;

    uint32_t prev_buttons = 0;

    // FFB update throttling & state tracking (~30 Hz for SideWinder FF2 HID-PID)
    float update_accum = 0.0f;
    float jolt_cooldown = 0.0f;
    bool effects_running = false;
    int32_t last_spring_coeff = -1;
    int32_t last_damper_coeff = -1;
    int32_t last_sine_mag = -1;
    uint32_t last_sine_period = 0;

    void release_effects() {
        stop_effects();
        safe_release(eff_spring);
        safe_release(eff_damper);
        safe_release(eff_sine);
        safe_release(eff_jolt);
    }

    void stop_effects() {
        if (eff_spring) eff_spring->Stop();
        if (eff_damper) eff_damper->Stop();
        if (eff_sine) eff_sine->Stop();
        if (eff_jolt) eff_jolt->Stop();
        effects_running = false;
        last_spring_coeff = -1;
        last_damper_coeff = -1;
        last_sine_mag = -1;
        last_sine_period = 0;
    }

    void create_ffb_effects() {
        if (!device || !ffb_capable || !exclusive_mode) return;

        DWORD axes[2] = { DIJOFS_X, DIJOFS_Y };
        LONG zero_dirs[2] = { 0, 0 };

        // 1. Dynamic 2-Axis Aerodynamic Centering Spring (GUID_Spring)
        {
            DICONDITION cond[2]{};
            for (int i = 0; i < 2; ++i) {
                cond[i].lOffset = 0;
                cond[i].lPositiveCoefficient = 3000;
                cond[i].lNegativeCoefficient = 3000;
                cond[i].dwPositiveSaturation = DI_FFNOMINALMAX;
                cond[i].dwNegativeSaturation = DI_FFNOMINALMAX;
                cond[i].lDeadBand = 400;
            }
            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
            eff.dwDuration = INFINITE;
            eff.dwSamplePeriod = 0;
            eff.dwGain = DI_FFNOMINALMAX;
            eff.dwTriggerButton = DIEB_NOTRIGGER;
            eff.dwTriggerRepeatInterval = 0;
            eff.cAxes = 2;
            eff.rgdwAxes = axes;
            eff.rglDirection = zero_dirs;
            eff.cbTypeSpecificParams = sizeof(cond);
            eff.lpvTypeSpecificParams = cond;

            HRESULT hr = device->CreateEffect(GUID_Spring, &eff, &eff_spring, nullptr);
            if (FAILED(hr)) {
                eff_spring = nullptr;
            }
        }

        // 2. Dynamic 2-Axis Hydraulic Stick Damper (GUID_Damper)
        {
            DICONDITION cond[2]{};
            for (int i = 0; i < 2; ++i) {
                cond[i].lOffset = 0;
                cond[i].lPositiveCoefficient = 2000;
                cond[i].lNegativeCoefficient = 2000;
                cond[i].dwPositiveSaturation = DI_FFNOMINALMAX;
                cond[i].dwNegativeSaturation = DI_FFNOMINALMAX;
                cond[i].lDeadBand = 200;
            }
            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
            eff.dwDuration = INFINITE;
            eff.dwSamplePeriod = 0;
            eff.dwGain = DI_FFNOMINALMAX;
            eff.dwTriggerButton = DIEB_NOTRIGGER;
            eff.dwTriggerRepeatInterval = 0;
            eff.cAxes = 2;
            eff.rgdwAxes = axes;
            eff.rglDirection = zero_dirs;
            eff.cbTypeSpecificParams = sizeof(cond);
            eff.lpvTypeSpecificParams = cond;

            HRESULT hr = device->CreateEffect(GUID_Damper, &eff, &eff_damper, nullptr);
            if (FAILED(hr)) {
                eff_damper = nullptr;
            }
        }

        // 3. Periodic Sine Rumble / Rotor Hum / Stall Buffet / Cannon Recoil (GUID_Sine)
        {
            LONG diag_dirs[2] = { 1, 1 };
            DIPERIODIC per{};
            per.dwMagnitude = 0;
            per.lOffset = 0;
            per.dwPhase = 0;
            per.dwPeriod = compute_ffb_period_us(16.0f);

            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
            eff.dwDuration = INFINITE;
            eff.dwSamplePeriod = 0;
            eff.dwGain = DI_FFNOMINALMAX;
            eff.dwTriggerButton = DIEB_NOTRIGGER;
            eff.dwTriggerRepeatInterval = 0;
            eff.cAxes = 2;
            eff.rgdwAxes = axes;
            eff.rglDirection = diag_dirs;
            eff.cbTypeSpecificParams = sizeof(per);
            eff.lpvTypeSpecificParams = &per;

            HRESULT hr = device->CreateEffect(GUID_Sine, &eff, &eff_sine, nullptr);
            if (FAILED(hr)) {
                eff_sine = nullptr;
            }
        }

        // 4. Short 120ms Directional Impulse for Flak / Explosion / Touchdown (GUID_ConstantForce)
        {
            LONG jolt_dirs[2] = { 1, 0 };
            DICONSTANTFORCE cf{};
            cf.lMagnitude = 0;

            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
            eff.dwDuration = 120000; // 120 ms
            eff.dwSamplePeriod = 0;
            eff.dwGain = DI_FFNOMINALMAX;
            eff.dwTriggerButton = DIEB_NOTRIGGER;
            eff.dwTriggerRepeatInterval = 0;
            eff.cAxes = 2;
            eff.rgdwAxes = axes;
            eff.rglDirection = jolt_dirs;
            eff.cbTypeSpecificParams = sizeof(cf);
            eff.lpvTypeSpecificParams = &cf;

            HRESULT hr = device->CreateEffect(GUID_ConstantForce, &eff, &eff_jolt, nullptr);
            if (FAILED(hr)) {
                eff_jolt = nullptr;
            }
        }

        ffb_enabled = (eff_spring != nullptr || eff_damper != nullptr || eff_sine != nullptr || eff_jolt != nullptr);
    }

    bool try_acquire() {
        if (!device) return false;
        HRESULT hr = device->Acquire();
        if (SUCCEEDED(hr) || hr == S_FALSE) {
            acquired = true;
            return true;
        }
        acquired = false;
        return false;
    }
};

FfbJoystick::FfbJoystick() : impl_(std::make_unique<Impl>()) {}

FfbJoystick::~FfbJoystick() {
    Shutdown();
}

bool FfbJoystick::Init(void* hwnd_ptr, bool enable_ffb) {
    Shutdown();

    impl_->hwnd = static_cast<HWND>(hwnd_ptr);
    impl_->window_active = true;

    HRESULT hr = DirectInput8Create(
        GetModuleHandleA(nullptr),
        DIRECTINPUT_VERSION,
        IID_IDirectInput8A,
        reinterpret_cast<void**>(&impl_->di8),
        nullptr);
    if (FAILED(hr) || !impl_->di8) {
        return false;
    }

    EnumContext ctx;
    ctx.mark_ffb = true;
    impl_->di8->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_devices_cb, &ctx, DIEDFL_ATTACHEDONLY | DIEDFL_FORCEFEEDBACK);
    ctx.mark_ffb = false;
    impl_->di8->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_devices_cb, &ctx, DIEDFL_ATTACHEDONLY);

    if (ctx.candidates.empty()) {
        safe_release(impl_->di8);
        return false;
    }

    // Prefer the first Force Feedback device (e.g. Microsoft SideWinder Force Feedback 2)
    size_t chosen_idx = 0;
    for (size_t i = 0; i < ctx.candidates.size(); ++i) {
        if (ctx.candidates[i].supports_ffb) {
            chosen_idx = i;
            break;
        }
    }

    const EnumCandidate& chosen = ctx.candidates[chosen_idx];
    hr = impl_->di8->CreateDevice(chosen.instance_guid, &impl_->device, nullptr);
    if (FAILED(hr) || !impl_->device) {
        safe_release(impl_->di8);
        return false;
    }

    hr = impl_->device->SetDataFormat(&c_dfDIJoystick2);
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    DIDEVCAPS caps{};
    caps.dwSize = sizeof(DIDEVCAPS);
    bool device_has_ffb = chosen.supports_ffb;
    if (SUCCEEDED(impl_->device->GetCapabilities(&caps))) {
        if ((caps.dwFlags & DIDC_FORCEFEEDBACK) != 0) {
            device_has_ffb = true;
        }
    }

    // Enumerate axes & configure ranges (-1000..+1000 for X/Y/Rz, 0..1000 for throttle)
    AxisConfigContext axis_ctx;
    axis_ctx.dev = impl_->device;
    impl_->device->EnumObjects(enum_objects_cb, &axis_ctx, DIDFT_AXIS);
    impl_->has_x = axis_ctx.has_x;
    impl_->has_y = axis_ctx.has_y;
    impl_->has_rz = axis_ctx.has_rz;
    impl_->has_z = axis_ctx.has_z;
    impl_->has_slider0 = axis_ctx.has_slider0;
    impl_->ffb_capable = device_has_ffb && (axis_ctx.ffb_actuator_count >= 1 || device_has_ffb);

    // Cooperative level: EXCLUSIVE | FOREGROUND is required by DirectInput 8 for HID-PID FFB.
    // If disabled or exclusive fails (e.g. headless capture), fall back cleanly to NONEXCLUSIVE | BACKGROUND.
    bool coop_ok = false;
    if (enable_ffb && impl_->ffb_capable && impl_->hwnd != nullptr) {
        hr = impl_->device->SetCooperativeLevel(impl_->hwnd, DISCL_EXCLUSIVE | DISCL_FOREGROUND);
        if (SUCCEEDED(hr)) {
            impl_->exclusive_mode = true;
            coop_ok = true;
            // Disable OS auto-centering spring so our dynamic aerodynamic spring drives the stick!
            set_dword_prop(impl_->device, DIPROP_AUTOCENTER, DIPROPAUTOCENTER_OFF);
            set_dword_prop(impl_->device, DIPROP_FFGAIN, DI_FFNOMINALMAX);
        }
    }

    if (!coop_ok) {
        DWORD flags = impl_->hwnd ? (DISCL_NONEXCLUSIVE | DISCL_BACKGROUND) : (DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
        hr = impl_->device->SetCooperativeLevel(impl_->hwnd, flags);
        if (FAILED(hr) && impl_->hwnd != nullptr) {
            hr = impl_->device->SetCooperativeLevel(impl_->hwnd, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND);
        }
        impl_->exclusive_mode = false;
        impl_->ffb_enabled = false;
    }

    if (impl_->exclusive_mode && enable_ffb && impl_->ffb_capable) {
        impl_->create_ffb_effects();
        // If exclusive acquire fails immediately because we're in a background process,
        // keep exclusive mode ready for WM_ACTIVATE unless CreateEffect failed completely.
        if (!impl_->ffb_enabled) {
            impl_->device->Unacquire();
            impl_->device->SetCooperativeLevel(impl_->hwnd, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
            impl_->exclusive_mode = false;
        }
    }

    impl_->try_acquire();
    impl_->device_name = chosen.product_name.empty() ? chosen.instance_name : chosen.product_name;
    impl_->connected = true;

    std::printf("[FFBJoystick] Detected: '%s' | FFB=%s | Exclusive=%s | Axes(X=%d Y=%d Rz=%d Slider=%d Z=%d)\n",
                impl_->device_name.c_str(),
                impl_->ffb_enabled ? "HARDWARE HID-PID ACTIVE" : (impl_->ffb_capable ? "SUPPORTED (STANDBY)" : "NONE"),
                impl_->exclusive_mode ? "YES" : "NO",
                impl_->has_x ? 1 : 0,
                impl_->has_y ? 1 : 0,
                impl_->has_rz ? 1 : 0,
                impl_->has_slider0 ? 1 : 0,
                impl_->has_z ? 1 : 0);

    return true;
}

void FfbJoystick::Shutdown() {
    if (!impl_) return;
    impl_->release_effects();
    if (impl_->device) {
        impl_->device->Unacquire();
        // Restore OS auto-center on shutdown so stick feels normal on desktop
        if (impl_->exclusive_mode && impl_->ffb_capable) {
            set_dword_prop(impl_->device, DIPROP_AUTOCENTER, DIPROPAUTOCENTER_ON);
        }
        safe_release(impl_->device);
    }
    safe_release(impl_->di8);
    impl_->connected = false;
    impl_->ffb_enabled = false;
    impl_->ffb_capable = false;
    impl_->exclusive_mode = false;
    impl_->acquired = false;
    impl_->prev_buttons = 0;
    impl_->device_name.clear();
}

void FfbJoystick::OnWindowActivate(bool active) {
    if (!impl_ || !impl_->connected) return;
    impl_->window_active = active;
    if (!active) {
        impl_->stop_effects();
        if (impl_->device && impl_->exclusive_mode) {
            impl_->device->Unacquire();
            impl_->acquired = false;
        }
    } else {
        impl_->try_acquire();
        // Force parameter re-download on next UpdateForceFeedback call
        impl_->last_spring_coeff = -1;
        impl_->last_damper_coeff = -1;
        impl_->last_sine_mag = -1;
    }
}

bool FfbJoystick::IsConnected() const {
    return impl_ && impl_->connected;
}

bool FfbJoystick::HasForceFeedback() const {
    return impl_ && impl_->connected && impl_->ffb_enabled;
}

bool FfbJoystick::SupportsForceFeedback() const {
    return impl_ && impl_->connected && impl_->ffb_capable;
}

const std::string& FfbJoystick::GetDeviceName() const {
    static const std::string kEmpty;
    return impl_ ? impl_->device_name : kEmpty;
}

bool FfbJoystick::Poll(float deadzone, bool invert_pitch, StickSample& out_sample) {
    out_sample = StickSample{};
    if (!impl_ || !impl_->connected || !impl_->device) {
        return false;
    }

    if (impl_->exclusive_mode && !impl_->window_active) {
        out_sample.connected = true;
        out_sample.ffb_active = impl_->ffb_enabled;
        return false;
    }

    HRESULT hr = impl_->device->Poll();
    if (FAILED(hr)) {
        if (!impl_->try_acquire()) {
            out_sample.connected = true;
            out_sample.ffb_active = impl_->ffb_enabled;
            return false;
        }
        hr = impl_->device->Poll();
    }

    DIJOYSTATE2 js{};
    hr = impl_->device->GetDeviceState(sizeof(DIJOYSTATE2), &js);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
        if (!impl_->try_acquire()) {
            out_sample.connected = true;
            out_sample.ffb_active = impl_->ffb_enabled;
            return false;
        }
        impl_->device->Poll();
        hr = impl_->device->GetDeviceState(sizeof(DIJOYSTATE2), &js);
    }
    if (FAILED(hr)) {
        return false;
    }

    out_sample.connected = true;
    out_sample.ffb_active = impl_->ffb_enabled;

    if (impl_->has_x) {
        out_sample.roll = apply_stick_curve(static_cast<float>(js.lX) / 1000.0f, deadzone);
    }
    if (impl_->has_y) {
        // DirectInput Y: push forward = -1000 (nose down), pull back = +1000 (nose up)
        float raw_pitch = static_cast<float>(js.lY) / 1000.0f;
        if (invert_pitch) raw_pitch = -raw_pitch;
        out_sample.pitch = apply_stick_curve(raw_pitch, deadzone);
    }
    if (impl_->has_rz) {
        out_sample.yaw = apply_stick_curve(static_cast<float>(js.lRz) / 1000.0f, deadzone);
    }

    if (impl_->has_slider0) {
        out_sample.throttle = normalize_throttle(js.rglSlider[0], 0, 1000, true);
        out_sample.throttle_valid = true;
    } else if (impl_->has_z) {
        out_sample.throttle = normalize_throttle(js.lZ, 0, 1000, true);
        out_sample.throttle_valid = true;
    }

    decode_pov_hat(js.rgdwPOV[0], out_sample.hat_yaw, out_sample.hat_pitch);

    uint32_t mask = 0;
    for (uint32_t i = 0; i < 32; ++i) {
        if ((js.rgbButtons[i] & 0x80u) != 0) {
            mask |= (1u << i);
        }
    }
    // TC2/AIX2 DirectInput convention on 8-button sticks (SideWinder FF2):
    // POV Hat UP -> virtual IDButton_8 (c_PICameraMode2), POV Hat DOWN -> virtual IDButton_10 (c_PICameraMode3)
    if (out_sample.hat_pitch > 0.55f)  mask |= (1u << 8);
    if (out_sample.hat_pitch < -0.55f) mask |= (1u << 10);
    out_sample.buttons_down = mask;
    out_sample.buttons_pressed = mask & ~impl_->prev_buttons;
    impl_->prev_buttons = mask;

    return true;
}

void FfbJoystick::ApplyToInput(const StickSample& s, PlayerInputState& in) const {
    if (!s.connected) return;

    in.joy_active = true;
    in.joy_roll = s.roll;
    in.joy_pitch = s.pitch;
    in.joy_yaw = s.yaw;
    in.joy_throttle = s.throttle;
    in.joy_throttle_valid = s.throttle_valid;
    in.joy_hat_yaw = s.hat_yaw;
    // POV Hat UP/DOWN switch cameras (IDButton_8 / IDButton_10 in TC2/AIX2 Controls.con),
    // so keep cockpit look horizontal (Left/Right) without tilting pitch on cam switches.
    in.joy_hat_pitch = (std::abs(s.hat_pitch) > 0.55f) ? 0.0f : s.hat_pitch;

    const auto down = [&](uint32_t idx) -> bool { return (s.buttons_down & (1u << idx)) != 0; };
    const auto pressed = [&](uint32_t idx) -> bool { return (s.buttons_pressed & (1u << idx)) != 0; };

    // Exact TC2 / AIX2 Profiles\0001\Controls.con SideWinder FF2 Heli & Jet Mapping:
    //   Btn 1 (IDButton_0, Trigger):   c_PIFire          -> Primary Fire
    //   Btn 2 (IDButton_1, Thumb):     c_PIAltFire       -> Secondary Fire / Missiles / Rockets
    //   Btn 3 (IDButton_2, Head L):    c_PIToggleWeapon  -> Toggle Weapon / Ordnance [V]
    //   Btn 4 (IDButton_3, Head R):    c_PICameraMode1   -> Cam 1: Inside Cockpit + Dash
    //   POV UP (IDButton_8):           c_PICameraMode2   -> Cam 2: Inside Virtual HUD (No Dash)
    //   POV DN (IDButton_10):          c_PICameraMode3   -> Cam 3: External Behind Follow (Close/Wide)
    //   Btn 5 (IDButton_4, Base 5):    Enter / Exit Aircraft [E]
    //   Btn 6 (IDButton_5, Base 6):    Cycle Camera [C]
    //   Btn 7 (IDButton_6, Base 7):    c_PISprint        -> Afterburner / StealthHeli Mach Turbo (hold)
    //   Btn 8 (IDButton_7, Base 8):    c_PIFlareFire     -> Countermeasure Flares [X]
    if (down(0))     in.fire = true;
    if (down(1))     in.alt_fire = true;
    if (pressed(2))  in.toggle_ordnance_v = true;
    if (pressed(3))  in.vehicle_cam_select = 0;
    if (pressed(8))  in.vehicle_cam_select = 1;
    if (pressed(10)) in.vehicle_cam_select = 2;
    if (pressed(4))  in.interact_e = true;
    if (pressed(5))  in.toggle_veh_cam_c = true;
    if (down(6))     in.turbo_shift = true;
    if (pressed(7))  in.deploy_flares_x = true;
}

void FfbJoystick::UpdateForceFeedback(const ForceFeedbackState& ffb, float strength_01, float dt_sec) {
    if (!impl_ || !impl_->connected || !impl_->ffb_enabled || !impl_->device) {
        return;
    }

    const float strength = clamp_val(strength_01, 0.0f, 1.0f);
    if (!ffb.active || strength <= 0.01f || !impl_->window_active) {
        if (impl_->effects_running) {
            impl_->stop_effects();
        }
        return;
    }

    if (!impl_->acquired && !impl_->try_acquire()) {
        return;
    }

    if (impl_->jolt_cooldown > 0.0f) {
        impl_->jolt_cooldown = std::max(0.0f, impl_->jolt_cooldown - dt_sec);
    }

    // Immediate directional impulse (flak/explosion/touchdown thump) bypasses 30Hz throttle
    const float jolt_mag_01 = std::hypot(ffb.jolt_x, ffb.jolt_y);
    if (impl_->eff_jolt && jolt_mag_01 > 0.08f && impl_->jolt_cooldown <= 0.0f) {
        LONG dirs[2] = {
            static_cast<LONG>(clamp_val(ffb.jolt_x, -1.0f, 1.0f) * 10000.0f),
            static_cast<LONG>(clamp_val(ffb.jolt_y, -1.0f, 1.0f) * 10000.0f)
        };
        if (dirs[0] == 0 && dirs[1] == 0) dirs[0] = 10000;

        DICONSTANTFORCE cf{};
        cf.lMagnitude = compute_ffb_coeff(std::min(jolt_mag_01, 1.0f), strength, 9500);

        DIEFFECT eff{};
        eff.dwSize = sizeof(DIEFFECT);
        eff.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
        eff.cAxes = 2;
        eff.rglDirection = dirs;
        eff.cbTypeSpecificParams = sizeof(cf);
        eff.lpvTypeSpecificParams = &cf;

        HRESULT hr = impl_->eff_jolt->SetParameters(
            &eff,
            DIEP_DIRECTION | DIEP_TYPESPECIFICPARAMS | DIEP_START);
        if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
            impl_->acquired = false;
        } else {
            impl_->jolt_cooldown = 0.14f;
            impl_->effects_running = true;
        }
    }

    // Throttle continuous HID-PID updates to ~30 Hz for smooth SideWinder FF2 microcontroller comms
    impl_->update_accum += dt_sec;
    if (impl_->effects_running && impl_->update_accum < (1.0f / 30.0f)) {
        return;
    }
    impl_->update_accum = 0.0f;

    // 1. Aerodynamic Centering Spring (GUID_Spring)
    if (impl_->eff_spring) {
        int32_t spring_coeff = compute_ffb_coeff(ffb.spring_gain, strength, 10000);
        if (!impl_->effects_running || std::abs(spring_coeff - impl_->last_spring_coeff) >= 120) {
            DICONDITION cond[2]{};
            for (int i = 0; i < 2; ++i) {
                cond[i].lOffset = 0;
                cond[i].lPositiveCoefficient = spring_coeff;
                cond[i].lNegativeCoefficient = spring_coeff;
                cond[i].dwPositiveSaturation = DI_FFNOMINALMAX;
                cond[i].dwNegativeSaturation = DI_FFNOMINALMAX;
                cond[i].lDeadBand = 400;
            }
            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.cbTypeSpecificParams = sizeof(cond);
            eff.lpvTypeSpecificParams = cond;

            DWORD flags = DIEP_TYPESPECIFICPARAMS | (!impl_->effects_running ? DIEP_START : DIEP_NORESTART);
            HRESULT hr = impl_->eff_spring->SetParameters(&eff, flags);
            if (SUCCEEDED(hr)) {
                impl_->last_spring_coeff = spring_coeff;
            } else if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                impl_->acquired = false;
                return;
            }
        }
    }

    // 2. Hydraulic Stick Damper (GUID_Damper)
    if (impl_->eff_damper) {
        int32_t damper_coeff = compute_ffb_coeff(ffb.damper_gain, strength, 7500);
        if (!impl_->effects_running || std::abs(damper_coeff - impl_->last_damper_coeff) >= 120) {
            DICONDITION cond[2]{};
            for (int i = 0; i < 2; ++i) {
                cond[i].lOffset = 0;
                cond[i].lPositiveCoefficient = damper_coeff;
                cond[i].lNegativeCoefficient = damper_coeff;
                cond[i].dwPositiveSaturation = DI_FFNOMINALMAX;
                cond[i].dwNegativeSaturation = DI_FFNOMINALMAX;
                cond[i].lDeadBand = 200;
            }
            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.cbTypeSpecificParams = sizeof(cond);
            eff.lpvTypeSpecificParams = cond;

            DWORD flags = DIEP_TYPESPECIFICPARAMS | (!impl_->effects_running ? DIEP_START : DIEP_NORESTART);
            HRESULT hr = impl_->eff_damper->SetParameters(&eff, flags);
            if (SUCCEEDED(hr)) {
                impl_->last_damper_coeff = damper_coeff;
            } else if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                impl_->acquired = false;
                return;
            }
        }
    }

    // 3. Periodic Sine Rumble: Rotor Hum / Stall Buffet / High-G Shudder / Cannon Recoil
    if (impl_->eff_sine) {
        const float recoil_scaled = clamp_val(ffb.recoil_kick, 0.0f, 1.0f) * 0.85f;
        const float buffet_clamped = clamp_val(ffb.buffet_mag, 0.0f, 1.0f);
        const bool recoil_dominant = recoil_scaled > buffet_clamped;
        const float sine_mag_01 = std::max(buffet_clamped, recoil_scaled);
        const float freq_hz = recoil_dominant ? 32.0f : ffb.buffet_freq_hz;

        int32_t sine_mag = compute_ffb_coeff(sine_mag_01, strength, 8500);
        uint32_t sine_period = compute_ffb_period_us(freq_hz);

        if (sine_mag < 120) {
            if (impl_->last_sine_mag != 0) {
                impl_->eff_sine->Stop();
                impl_->last_sine_mag = 0;
            }
        } else if (!impl_->effects_running ||
                   impl_->last_sine_mag == 0 ||
                   std::abs(sine_mag - impl_->last_sine_mag) >= 150 ||
                   std::abs(static_cast<int32_t>(sine_period) - static_cast<int32_t>(impl_->last_sine_period)) >= 4000) {
            DIPERIODIC per{};
            per.dwMagnitude = static_cast<DWORD>(sine_mag);
            per.lOffset = 0;
            per.dwPhase = 0;
            per.dwPeriod = sine_period;

            DIEFFECT eff{};
            eff.dwSize = sizeof(DIEFFECT);
            eff.cbTypeSpecificParams = sizeof(per);
            eff.lpvTypeSpecificParams = &per;

            DWORD flags = DIEP_TYPESPECIFICPARAMS | ((!impl_->effects_running || impl_->last_sine_mag <= 0) ? DIEP_START : DIEP_NORESTART);
            HRESULT hr = impl_->eff_sine->SetParameters(&eff, flags);
            if (SUCCEEDED(hr)) {
                impl_->last_sine_mag = sine_mag;
                impl_->last_sine_period = sine_period;
            } else if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                impl_->acquired = false;
                return;
            }
        }
    }

    impl_->effects_running = true;
}

void FfbJoystick::StopAllEffects() {
    if (impl_) {
        impl_->stop_effects();
    }
}

void InputModeArbiter::Reset() {
    stick_mode = false;
    prev_in_aircraft = false;
    prev_sample_init = false;
    prev_roll = 0.0f;
    prev_pitch = 0.0f;
    prev_yaw = 0.0f;
    prev_throttle = 0.5f;
    rest_roll = 0.0f;
    rest_pitch = 0.0f;
    rest_yaw = 0.0f;
    stick_idle_timer = 0.0f;
    stick_still_timer = 0.0f;
    throttle_move_accum = 0.0f;
    mouse_vec_x = 0.0f;
    mouse_vec_y = 0.0f;
}

bool InputModeArbiter::Update(
    float dt_sec,
    bool in_aircraft,
    bool stick_connected,
    bool stick_enabled,
    const StickSample& sample,
    const PlayerInputState& mkb_input)
{
    const float dt = clamp_val(dt_sec, 0.0005f, 0.1f);
    const bool prev_mode = stick_mode;

    if (!stick_connected || !stick_enabled) {
        stick_mode = false;
        stick_idle_timer = 0.0f;
        stick_still_timer = 0.0f;
        throttle_move_accum = 0.0f;
        mouse_vec_x = 0.0f;
        mouse_vec_y = 0.0f;
        prev_in_aircraft = in_aircraft;
        prev_sample_init = false;
        return (stick_mode != prev_mode);
    }

    if (!prev_sample_init) {
        prev_roll = sample.roll;
        prev_pitch = sample.pitch;
        prev_yaw = sample.yaw;
        prev_throttle = sample.throttle_valid ? sample.throttle : 0.5f;
        rest_roll = sample.roll;
        rest_pitch = sample.pitch;
        rest_yaw = sample.yaw;
        prev_sample_init = true;
    }

    const bool boarded_aircraft = (!prev_in_aircraft && in_aircraft);
    const bool exited_aircraft  = (prev_in_aircraft && !in_aircraft);
    prev_in_aircraft = in_aircraft;

    // 1. Measure REAL stick activity via deltas (so a parked throttle at 75% NEVER locks out Mouse/KB!)
    const float d_roll  = std::fabs(sample.roll - prev_roll);
    const float d_pitch = std::fabs(sample.pitch - prev_pitch);
    const float d_yaw   = std::fabs(sample.yaw - prev_yaw);
    const float axis_delta = d_roll + d_pitch + d_yaw;

    const float thr_delta = sample.throttle_valid ? std::fabs(sample.throttle - prev_throttle) : 0.0f;
    throttle_move_accum = std::max(0.0f, throttle_move_accum - 0.45f * dt) + thr_delta;
    if (throttle_move_accum > 1.0f) throttle_move_accum = 1.0f;

    const float axis_mag = std::max(std::fabs(sample.roll), std::max(std::fabs(sample.pitch), std::fabs(sample.yaw)));
    const float rest_dev = std::max(
        std::fabs(sample.roll - rest_roll),
        std::max(std::fabs(sample.pitch - rest_pitch), std::fabs(sample.yaw - rest_yaw)));
    const bool stick_btn_or_hat =
        (sample.buttons_down != 0u) ||
        (sample.buttons_pressed != 0u) ||
        (std::fabs(sample.hat_yaw) > 0.05f) ||
        (std::fabs(sample.hat_pitch) > 0.05f);

    // Deliberate stick engagement (used to swap MKB -> Stick immediately on frame 0!)
    const bool stick_takeover =
        (rest_dev > 0.09f) ||
        (axis_delta > 0.045f) ||
        (throttle_move_accum > 0.045f) ||
        stick_btn_or_hat;

    // Active stick holding while already in Stick mode
    const bool stick_actively_held =
        (axis_mag > 0.08f) ||
        (axis_delta > 0.015f) ||
        (throttle_move_accum > 0.032f) ||
        stick_btn_or_hat;

    // Only allow "parked slightly off-center" release when stick is near rest (<= 0.16) and NOT actively banking!
    const bool stick_physically_moving_or_banked =
        (axis_mag > 0.16f) ||
        (axis_delta > 0.015f) ||
        (throttle_move_accum > 0.032f) ||
        stick_btn_or_hat;

    if (stick_actively_held) {
        stick_idle_timer = 0.0f;
    } else {
        stick_idle_timer = std::min(stick_idle_timer + dt, 10.0f);
    }

    if (stick_physically_moving_or_banked) {
        stick_still_timer = 0.0f;
    } else {
        stick_still_timer = std::min(stick_still_timer + dt, 10.0f);
    }

    // 2. Measure REAL Mouse & Keyboard steering/aim/fire intent via signed decaying 2D displacement vector!
    //    Oscillating FFB desk jitter (+/-3px) cancels out to ~0px, while a smooth human mouse move accumulates cleanly.
    const float vec_decay = std::exp(-8.5f * dt);
    mouse_vec_x *= vec_decay;
    mouse_vec_y *= vec_decay;
    const float frame_mouse_px = std::fabs(mkb_input.mouse_dx) + std::fabs(mkb_input.mouse_dy);
    if (frame_mouse_px > 1.5f) {
        mouse_vec_x = clamp_val(mouse_vec_x + mkb_input.mouse_dx, -240.0f, 240.0f);
        mouse_vec_y = clamp_val(mouse_vec_y + mkb_input.mouse_dy, -240.0f, 240.0f);
    }
    const float mouse_disp_px = std::sqrt(mouse_vec_x * mouse_vec_x + mouse_vec_y * mouse_vec_y);

    const bool mkb_steer_key =
        (std::fabs(mkb_input.move_forward) > 0.10f) ||
        (std::fabs(mkb_input.move_right) > 0.10f) ||
        mkb_input.jump ||
        mkb_input.crouch ||
        mkb_input.fire ||
        mkb_input.alt_fire;
    const bool mkb_mouse_deliberate = (mouse_disp_px >= 24.0f);
    const bool mkb_mouse_strong     = (mouse_disp_px >= 42.0f);

    // 3. State transitions
    if (exited_aircraft) {
        // Bailing out / exiting to foot or ground: ALWAYS hand back cleanly to Mouse/KB!
        stick_mode = false;
        rest_roll = sample.roll;
        rest_pitch = sample.pitch;
        rest_yaw = sample.yaw;
        throttle_move_accum = 0.0f;
        mouse_vec_x = 0.0f;
        mouse_vec_y = 0.0f;
    } else if (boarded_aircraft) {
        // Boarding an aircraft: pre-arm stick mode with stick_idle_timer ready so EITHER stick OR mouse/WASD wins instantly!
        stick_mode = true;
        stick_idle_timer = 0.12f;
        stick_still_timer = 0.12f;
        throttle_move_accum = 0.0f;
        mouse_vec_x = 0.0f;
        mouse_vec_y = 0.0f;
        rest_roll = 0.0f;
        rest_pitch = 0.0f;
        rest_yaw = 0.0f;
    } else if (!stick_mode) {
        // Currently Mouse & Keyboard -> instant 0ms switch to Flight Stick on any intentional stick/throttle/button move!
        if (stick_takeover) {
            stick_mode = true;
            stick_idle_timer = 0.0f;
            stick_still_timer = 0.0f;
            mouse_vec_x = 0.0f;
            mouse_vec_y = 0.0f;
            rest_roll = 0.0f;
            rest_pitch = 0.0f;
            rest_yaw = 0.0f;
        }
    } else {
        // Currently Flight Stick -> near-instant (~0.08-0.12s) switch to Mouse & Keyboard on deliberate MKB input!
        // Note: Utility keys (Shift turbo, C cam, V ordnance, X flares, E exit, F1/F2) NEVER trigger a swap.
        const bool stick_centered_idle = (stick_idle_timer >= 0.08f);
        const bool stick_parked_still  = (stick_still_timer >= 0.15f);
        const bool want_mkb_swap =
            (stick_centered_idle && (mkb_steer_key || mkb_mouse_deliberate)) ||
            (stick_parked_still  && (mkb_steer_key || mkb_mouse_strong));

        if (want_mkb_swap) {
            stick_mode = false;
            rest_roll = sample.roll;
            rest_pitch = sample.pitch;
            rest_yaw = sample.yaw;
            throttle_move_accum = 0.0f;
            mouse_vec_x = 0.0f;
            mouse_vec_y = 0.0f;
        }
    }

    prev_roll = sample.roll;
    prev_pitch = sample.pitch;
    prev_yaw = sample.yaw;
    if (sample.throttle_valid) {
        prev_throttle = sample.throttle;
    }

    return (stick_mode != prev_mode);
}

} // namespace turncoat::input
