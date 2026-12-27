#include "dx12_shaders.h"

#include <dxcapi.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace turncoat::render::dx12 {

namespace {

uint64_t fnv1a_64(const void* data, size_t len, uint64_t seed = 14695981039346656037ULL) {
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(p[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::wstring utf8_to_wide(const char* s) {
    if (!s || !*s) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

HMODULE load_dxc_dll_from_candidates(const wchar_t* dll_name) {
    // 1. Check alongside the executable / current working directory / PATH first
    if (HMODULE h = LoadLibraryW(dll_name)) return h;

    // 2. Check installed Windows 11 / 10 SDK x64 bin folders (newest first)
    static const wchar_t* kSdkDirs[] = {
        L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.26100.0\\x64\\",
        L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.22621.0\\x64\\",
        L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.22000.0\\x64\\",
        L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\10.0.19041.0\\x64\\"
    };
    for (const wchar_t* dir : kSdkDirs) {
        std::wstring full = std::wstring(dir) + dll_name;
        if (HMODULE h = LoadLibraryW(full.c_str())) {
            return h;
        }
    }
    return nullptr;
}

} // namespace

bool Dx12ShaderCompiler::Init(const std::string& cache_dir, std::string* out_error) {
    Shutdown();
    cache_dir_ = cache_dir;
    if (!cache_dir_.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(cache_dir_, ec);
    }

    // Preload dxil.dll so DXC signs DXIL binaries cleanly for non-developer mode GPUs too
    dxil_dll_ = load_dxc_dll_from_candidates(L"dxil.dll");
    dxc_dll_ = load_dxc_dll_from_candidates(L"dxcompiler.dll");
    if (!dxc_dll_) {
        if (out_error) *out_error = "Could not load dxcompiler.dll (Windows 10/11 SDK)";
        return false;
    }

    auto create_fn = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(dxc_dll_, "DxcCreateInstance"));
    if (!create_fn) {
        if (out_error) *out_error = "DxcCreateInstance not found in dxcompiler.dll";
        Shutdown();
        return false;
    }

    IDxcUtils* utils = nullptr;
    IDxcCompiler3* compiler = nullptr;
    if (FAILED(create_fn(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) || !utils) {
        if (out_error) *out_error = "DxcCreateInstance(CLSID_DxcUtils) failed";
        Shutdown();
        return false;
    }
    if (FAILED(create_fn(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))) || !compiler) {
        utils->Release();
        if (out_error) *out_error = "DxcCreateInstance(CLSID_DxcCompiler) failed";
        Shutdown();
        return false;
    }

    dxc_utils_ = utils;
    dxc_compiler_ = compiler;
    ready_ = true;
    return true;
}

void Dx12ShaderCompiler::Shutdown() {
    if (dxc_compiler_) {
        static_cast<IDxcCompiler3*>(dxc_compiler_)->Release();
        dxc_compiler_ = nullptr;
    }
    if (dxc_utils_) {
        static_cast<IDxcUtils*>(dxc_utils_)->Release();
        dxc_utils_ = nullptr;
    }
    if (dxc_dll_) {
        FreeLibrary(dxc_dll_);
        dxc_dll_ = nullptr;
    }
    if (dxil_dll_) {
        FreeLibrary(dxil_dll_);
        dxil_dll_ = nullptr;
    }
    ready_ = false;
}

bool Dx12ShaderCompiler::CompileSM66(
    const char* hlsl_source,
    size_t hlsl_len,
    const char* entry_point,
    const char* target_profile,
    const std::vector<std::wstring>& defines,
    ShaderBytecode& out_bytecode,
    std::string* out_error) const
{
    out_bytecode.dxil.clear();
    if (!ready_ || !hlsl_source || hlsl_len == 0u || !entry_point || !target_profile) {
        if (out_error) *out_error = "Dx12ShaderCompiler not initialized or invalid args";
        return false;
    }

    // Compute deterministic cache hash (source + entry + target + defines + compiler flag version)
    uint64_t key = fnv1a_64("DX12_SM66_V1", 12);
    key = fnv1a_64(hlsl_source, hlsl_len, key);
    key = fnv1a_64(entry_point, std::strlen(entry_point), key);
    key = fnv1a_64(target_profile, std::strlen(target_profile), key);
    for (const auto& d : defines) {
        key = fnv1a_64(d.data(), d.size() * sizeof(wchar_t), key);
    }

    std::string cache_path;
    if (!cache_dir_.empty()) {
        char fname[64];
        std::snprintf(fname, sizeof(fname), "%s_%016llx.dxil", entry_point, static_cast<unsigned long long>(key));
        cache_path = cache_dir_ + "/" + fname;

        std::ifstream ifs(cache_path, std::ios::binary | std::ios::ate);
        if (ifs.is_open()) {
            const std::streamsize sz = ifs.tellg();
            if (sz > 64) {
                ifs.seekg(0, std::ios::beg);
                out_bytecode.dxil.resize(static_cast<size_t>(sz));
                // The container knows its length, which gives away files that were not written completely
                uint32_t length = 0u;
                if (ifs.read(reinterpret_cast<char*>(out_bytecode.dxil.data()), sz)) std::memcpy(&length, out_bytecode.dxil.data() + 24, 4u);
                if (length == static_cast<uint32_t>(sz) && std::memcmp(out_bytecode.dxil.data(), "DXBC", 4u) == 0) {
                    return true;
                }
                out_bytecode.dxil.clear();
            }
        }
    }

    auto* compiler = static_cast<IDxcCompiler3*>(dxc_compiler_);
    const std::wstring w_entry = utf8_to_wide(entry_point);
    const std::wstring w_target = utf8_to_wide(target_profile);

    std::vector<std::wstring> owned_args;
    owned_args.push_back(L"-E");
    owned_args.push_back(w_entry);
    owned_args.push_back(L"-T");
    owned_args.push_back(w_target);
    owned_args.push_back(L"-HV");
    owned_args.push_back(L"2021");
    owned_args.push_back(L"-O3");
    owned_args.push_back(L"-WX"); // Warnings as errors!
    owned_args.push_back(L"-Qstrip_debug");
    owned_args.push_back(L"-Qstrip_reflect");
    for (const auto& d : defines) {
        owned_args.push_back(L"-D");
        owned_args.push_back(d);
    }

    std::vector<LPCWSTR> arg_ptrs;
    arg_ptrs.reserve(owned_args.size());
    for (const auto& a : owned_args) {
        arg_ptrs.push_back(a.c_str());
    }

    DxcBuffer src_buf{};
    src_buf.Ptr = hlsl_source;
    src_buf.Size = hlsl_len;
    src_buf.Encoding = DXC_CP_UTF8;

    Microsoft::WRL::ComPtr<IDxcResult> res;
    HRESULT hr = compiler->Compile(
        &src_buf,
        arg_ptrs.data(),
        static_cast<UINT32>(arg_ptrs.size()),
        nullptr,
        IID_PPV_ARGS(&res));

    if (FAILED(hr) || !res) {
        if (out_error) *out_error = std::string("DXC Compile call failed for ") + entry_point;
        return false;
    }

    HRESULT status = S_OK;
    res->GetStatus(&status);
    if (FAILED(status)) {
        Microsoft::WRL::ComPtr<IDxcBlobUtf8> err_blob;
        if (SUCCEEDED(res->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&err_blob), nullptr)) &&
            err_blob && err_blob->GetStringLength() > 0) {
            if (out_error) {
                *out_error = std::string("[DXC ") + entry_point + "/" + target_profile + "] " +
                             std::string(err_blob->GetStringPointer(), err_blob->GetStringLength());
            }
        } else if (out_error) {
            *out_error = std::string("DXC compile failed for ") + entry_point;
        }
        return false;
    }

    Microsoft::WRL::ComPtr<IDxcBlob> obj_blob;
    if (FAILED(res->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&obj_blob), nullptr)) || !obj_blob || obj_blob->GetBufferSize() == 0) {
        if (out_error) *out_error = std::string("DXC produced empty bytecode for ") + entry_point;
        return false;
    }

    out_bytecode.dxil.resize(obj_blob->GetBufferSize());
    std::memcpy(out_bytecode.dxil.data(), obj_blob->GetBufferPointer(), obj_blob->GetBufferSize());

    if (!cache_path.empty()) {
        std::ofstream ofs(cache_path, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs.write(reinterpret_cast<const char*>(out_bytecode.dxil.data()),
                      static_cast<std::streamsize>(out_bytecode.dxil.size()));
        }
    }
    return true;
}

} // namespace turncoat::render::dx12
