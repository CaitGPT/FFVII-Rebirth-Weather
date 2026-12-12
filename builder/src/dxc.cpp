// Port of dxctool.py: minimal COM calls into dxcompiler.dll and dxil.dll.
#include "dxc.hpp"

#include <windows.h>
#include <unknwn.h>

#include <algorithm>

namespace fs = std::filesystem;

namespace {

// Only the vtable order matters; the methods we never call keep placeholder signatures.
struct IDxcBlob : IUnknown {
    virtual LPVOID STDMETHODCALLTYPE GetBufferPointer() = 0;
    virtual SIZE_T STDMETHODCALLTYPE GetBufferSize() = 0;
};
struct IDxcLibrary : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetMalloc(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateBlobFromBlob(void*, UINT32, UINT32, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateBlobFromFile(void*, void*, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingFromPinned(const void*, UINT32, UINT32, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingOnHeapCopy(const void*, UINT32, UINT32, IDxcBlob**) = 0;
};
struct IDxcOperationResult : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetStatus(HRESULT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResult(IDxcBlob**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetErrorBuffer(IDxcBlob**) = 0;
};
struct IDxcAssembler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE AssembleToContainer(IDxcBlob*, IDxcOperationResult**) = 0;
};
struct IDxcValidator : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Validate(IDxcBlob*, UINT32, IDxcOperationResult**) = 0;
};
struct IDxcCompiler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Compile(void*, void*, void*, void*, void*, UINT32, void*, UINT32, void*, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Preprocess(void*, void*, void*, void*, UINT32, void*, UINT32, void*, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Disassemble(IDxcBlob*, IDxcBlob**) = 0;
};
struct IDxcVersionInfo : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetVersion(UINT32*, UINT32*) = 0;
};

constexpr GUID CLSID_DxcLibrary = {0x6245d6af, 0x66e0, 0x48fd, {0x80, 0xb4, 0x4d, 0x27, 0x17, 0x96, 0x74, 0x8c}};
constexpr GUID IID_IDxcLibrary = {0xe5204dc7, 0xd18c, 0x4c3c, {0xbd, 0xfb, 0x85, 0x16, 0x73, 0x98, 0x0f, 0xe7}};
constexpr GUID CLSID_DxcAssembler = {0xd728db68, 0xf903, 0x4f80, {0x94, 0xcd, 0xdc, 0xcf, 0x76, 0xec, 0x71, 0x51}};
constexpr GUID IID_IDxcAssembler = {0x091f7a26, 0x1c1f, 0x4948, {0x90, 0x4b, 0xe6, 0xe3, 0xa8, 0xa7, 0x71, 0xd5}};
constexpr GUID CLSID_DxcValidator = {0x8ca3e215, 0xf728, 0x4cf3, {0x8c, 0xdd, 0x88, 0xaf, 0x91, 0x75, 0x87, 0xa1}};
constexpr GUID IID_IDxcValidator = {0xa6e82bd2, 0x1fd7, 0x4826, {0x98, 0x11, 0x28, 0x57, 0xe7, 0x97, 0xf4, 0x9a}};
constexpr GUID CLSID_DxcCompiler = {0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};
constexpr GUID IID_IDxcCompiler = {0x8c210bf3, 0x011f, 0x4422, {0x8d, 0x70, 0x6f, 0x9a, 0xcb, 0x8d, 0xb6, 0x17}};
constexpr GUID IID_IDxcVersionInfo = {0xb04f5b50, 0x2059, 0x4f12, {0xa8, 0xff, 0xa1, 0xe0, 0xcd, 0xe1, 0xcc, 0x7e}};

using CreateFn = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
CreateFn g_comp_create = nullptr, g_dxil_create = nullptr;
IDxcLibrary* g_lib = nullptr;
IDxcCompiler* g_compiler = nullptr;

template <class T> struct Ptr {
    T* p = nullptr;
    ~Ptr() {
        if (p) p->Release();
    }
    T** out() { return &p; }
    T* operator->() const { return p; }
};

template <class T> T* create(CreateFn fn, const GUID& clsid, const GUID& iid) {
    void* p = nullptr;
    HRESULT hr = fn(clsid, iid, &p);
    if (hr != 0) throw PatchError("DxcCreateInstance " + std::to_string(static_cast<unsigned long>(hr)));
    return static_cast<T*>(p);
}

std::string ver_of(CreateFn fn, const GUID& clsid, const GUID& iid) {
    try {
        IUnknown* o = create<IUnknown>(fn, clsid, iid);
        IDxcVersionInfo* vi = nullptr;
        std::string s = "?";
        if (o->QueryInterface(IID_IDxcVersionInfo, reinterpret_cast<void**>(&vi)) == 0 && vi) {
            UINT32 ma = 0, mi = 0;
            vi->GetVersion(&ma, &mi);
            s = std::to_string(ma) + "." + std::to_string(mi);
            vi->Release();
        }
        o->Release();
        return s;
    } catch (const std::exception&) {
        return "?";
    }
}

IDxcBlob* blob_from(const void* p, size_t n) {
    IDxcBlob* b = nullptr;
    HRESULT hr = g_lib->CreateBlobWithEncodingOnHeapCopy(p, static_cast<UINT32>(n), 0, &b);
    if (hr) throw PatchError("blob " + std::to_string(static_cast<unsigned long>(hr)));
    return b;
}

Bytes blob_bytes(IDxcBlob* b) {
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return Bytes(p, p + b->GetBufferSize());
}

DxcResult opresult(IDxcOperationResult* res) {
    DxcResult r{};
    HRESULT st = 0;
    res->GetStatus(&st);
    r.status = st;
    Ptr<IDxcBlob> out, err;
    res->GetResult(out.out());
    res->GetErrorBuffer(err.out());
    if (out.p) r.data = blob_bytes(out.p);
    if (err.p) {
        Bytes e = blob_bytes(err.p);
        r.msg.assign(e.begin(), e.end());
    }
    return r;
}

bool try_folder(const fs::path& dir, std::string& why) {
    fs::path c = dir / L"dxcompiler.dll", d = dir / L"dxil.dll";
    std::error_code ec;
    if (!fs::exists(c, ec) || !fs::exists(d, ec)) return false;
    HMODULE hc = LoadLibraryExW(c.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HMODULE hd = LoadLibraryExW(d.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!hc || !hd) {
        why += "\n  " + dir.u8string() + ": could not load (error " + std::to_string(GetLastError()) + ")";
        if (hc) FreeLibrary(hc);
        if (hd) FreeLibrary(hd);
        return false;
    }
    g_comp_create = reinterpret_cast<CreateFn>(GetProcAddress(hc, "DxcCreateInstance"));
    g_dxil_create = reinterpret_cast<CreateFn>(GetProcAddress(hd, "DxcCreateInstance"));
    if (!g_comp_create || !g_dxil_create) {
        why += "\n  " + dir.u8string() + ": not the DirectX Shader Compiler";
        return false;
    }
    return true;
}

std::vector<fs::path> sdk_folders() {
    std::vector<fs::path> roots;
    wchar_t buf[MAX_PATH];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots", L"KitsRoot10",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, buf, &sz) == ERROR_SUCCESS)
        roots.emplace_back(buf);
    roots.emplace_back(L"C:\\Program Files (x86)\\Windows Kits\\10");
    std::vector<fs::path> out;
    for (const auto& r : roots) {
        // the version we tested first, then the others, newest first
        out.push_back(r / L"bin" / L"10.0.26100.0" / L"x64");
        std::vector<std::wstring> vers;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(r / L"bin", ec))
            if (e.is_directory(ec) && e.path().filename().wstring().rfind(L"10.", 0) == 0)
                vers.push_back(e.path().filename().wstring());
        std::sort(vers.begin(), vers.end(), [](const std::wstring& a, const std::wstring& b) {
            auto key = [](const std::wstring& s) {
                std::vector<int> v;
                size_t p = 0;
                while (p < s.size()) {
                    v.push_back(_wtoi(s.c_str() + p));
                    p = s.find(L'.', p);
                    if (p == std::wstring::npos) break;
                    ++p;
                }
                return v;
            };
            return key(a) > key(b);
        });
        for (const auto& v : vers) out.push_back(r / L"bin" / v / L"x64");
        out.push_back(r / L"Redist" / L"D3D" / L"x64");
    }
    return out;
}

}  // namespace

DxcInfo dxc_load(const fs::path& exe_dir) {
    std::string why;
    std::vector<fs::path> candidates = {exe_dir};
    for (auto& p : sdk_folders()) candidates.push_back(p);
    for (const auto& dir : candidates) {
        if (!try_folder(dir, why)) continue;
        g_lib = create<IDxcLibrary>(g_comp_create, CLSID_DxcLibrary, IID_IDxcLibrary);
        DxcInfo info;
        info.folder = dir;
        info.compiler_version = ver_of(g_comp_create, CLSID_DxcCompiler, IID_IDxcCompiler);
        info.validator_version = ver_of(g_dxil_create, CLSID_DxcValidator, IID_IDxcValidator);
        return info;
    }
    throw Fatal(
        "The DirectX Shader Compiler was not found. Put dxcompiler.dll and dxil.dll (from Microsoft's "
        "DirectXShaderCompiler release, bin\\x64) next to WeatherFoliageBuilder.exe, or install the Windows SDK." +
        why);
}

std::string dxc_disassemble(const Bytes& container) {
    if (!g_compiler) g_compiler = create<IDxcCompiler>(g_comp_create, CLSID_DxcCompiler, IID_IDxcCompiler);
    Ptr<IDxcBlob> b, out;
    b.p = blob_from(container.data(), container.size());
    HRESULT hr = g_compiler->Disassemble(b.p, out.out());
    if (hr || !out.p) throw PatchError("disasm hr " + std::to_string(static_cast<unsigned long>(hr)));
    Bytes t = blob_bytes(out.p);
    return std::string(t.begin(), t.end());
}

DxcResult dxc_assemble(const std::string& ll_text) {
    Ptr<IDxcAssembler> asmb;
    asmb.p = create<IDxcAssembler>(g_comp_create, CLSID_DxcAssembler, IID_IDxcAssembler);
    Ptr<IDxcBlob> b;
    b.p = blob_from(ll_text.data(), ll_text.size());
    Ptr<IDxcOperationResult> res;
    HRESULT hr = asmb->AssembleToContainer(b.p, res.out());
    if (hr || !res.p) throw PatchError("assemble hr " + std::to_string(static_cast<unsigned long>(hr)));
    return opresult(res.p);
}

DxcResult dxc_validate(const Bytes& container, bool sign) {
    Ptr<IDxcValidator> val;
    val.p = create<IDxcValidator>(g_dxil_create, CLSID_DxcValidator, IID_IDxcValidator);
    Ptr<IDxcBlob> b;
    b.p = blob_from(container.data(), container.size());
    Ptr<IDxcOperationResult> res;
    HRESULT hr = val->Validate(b.p, sign ? 1u : 0u, res.out());
    if (hr || !res.p) throw PatchError("validate hr " + std::to_string(static_cast<unsigned long>(hr)));
    DxcResult r = opresult(res.p);
    r.data = blob_bytes(b.p);  // signed in place
    return r;
}

std::vector<std::pair<std::string, Bytes>> dxbc_parts(const Bytes& c) {
    if (c.size() < 32) throw PatchError("container too small");
    uint32_t n = rd<uint32_t>(&c[28]);
    if (32 + 4ull * n > c.size()) throw PatchError("container damaged");
    std::vector<std::pair<std::string, Bytes>> out;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t o = rd<uint32_t>(&c[32 + 4 * k]);
        if (o + 8ull > c.size()) throw PatchError("container damaged");
        uint32_t sz = rd<uint32_t>(&c[o + 4]);
        if (o + 8ull + sz > c.size()) throw PatchError("container damaged");
        out.emplace_back(std::string(reinterpret_cast<const char*>(&c[o]), 4), Bytes(c.begin() + o + 8, c.begin() + o + 8 + sz));
    }
    return out;
}

Bytes dxbc_build(const std::vector<std::pair<std::string, Bytes>>& parts) {
    uint32_t n = static_cast<uint32_t>(parts.size());
    uint32_t hdr = 32 + 4 * n;
    std::vector<uint32_t> offs;
    Bytes body;
    for (const auto& [fcc, data] : parts) {
        offs.push_back(hdr + static_cast<uint32_t>(body.size()));
        append(body, fcc.data(), 4);
        put<uint32_t>(body, static_cast<uint32_t>(data.size()));
        append(body, data);
    }
    uint32_t total = hdr + static_cast<uint32_t>(body.size());
    Bytes c = {'D', 'X', 'B', 'C'};
    c.resize(20, 0);
    put<uint16_t>(c, 1);
    put<uint16_t>(c, 0);
    put<uint32_t>(c, total);
    put<uint32_t>(c, n);
    for (uint32_t o : offs) put<uint32_t>(c, o);
    append(c, body);
    return c;
}
