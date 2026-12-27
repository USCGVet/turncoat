#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::render::dx12 {

struct ShaderBytecode {
    std::vector<uint8_t> dxil;
    bool valid() const { return !dxil.empty(); }
    D3D12_SHADER_BYTECODE AsD3D12() const {
        return { dxil.data(), dxil.size() };
    }
};

class Dx12ShaderCompiler {
public:
    Dx12ShaderCompiler() = default;
    ~Dx12ShaderCompiler() { Shutdown(); }
    Dx12ShaderCompiler(const Dx12ShaderCompiler&) = delete;
    Dx12ShaderCompiler& operator=(const Dx12ShaderCompiler&) = delete;

    // Loads dxcompiler.dll (SDK 10.0.26100.0 or local bin) and prepares SM 6.6 compiler + DXIL disk cache.
    bool Init(const std::string& cache_dir = "cache/dxil", std::string* out_error = nullptr);
    void Shutdown();

    // Compiles HLSL source string to Shader Model 6.6 DXIL with -WX (warnings as errors!).
    bool CompileSM66(
        const char* hlsl_source,
        size_t hlsl_len,
        const char* entry_point,
        const char* target_profile, // e.g. "vs_6_6", "ps_6_6", "cs_6_6"
        const std::vector<std::wstring>& defines,
        ShaderBytecode& out_bytecode,
        std::string* out_error = nullptr) const;

    bool IsReady() const { return ready_; }

private:
    bool ready_ = false;
    std::string cache_dir_;
    HMODULE dxc_dll_ = nullptr;
    HMODULE dxil_dll_ = nullptr;
    void* dxc_utils_ = nullptr;    // IDxcUtils*
    void* dxc_compiler_ = nullptr; // IDxcCompiler3*
};

} // namespace turncoat::render::dx12
