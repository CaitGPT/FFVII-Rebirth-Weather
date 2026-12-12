// Reflection helpers for Weather Native: object handles that notice garbage collection, fields read and written by
// property path, and UFunction calls with named arguments. Everything is found by name through UE4SS's reflection
// and cached per class; nothing depends on a build's addresses.
//
// Probe 2 (2026-12-11) froze the game three times by calling into objects the garbage collector had already removed
// (a spawned 2D sound nothing referenced; a wind asset swapped out of a level). Every engine object the core keeps is
// held as a Ref and checked before each use.
#pragma once
#include <Unreal/UObject.hpp>
#include <Unreal/UClass.hpp>
#include <Unreal/UFunction.hpp>
#include <Unreal/UStruct.hpp>
#include <Unreal/UScriptStruct.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/FProperty.hpp>
#include <Unreal/UObjectArray.hpp>
#include <Unreal/UnrealFlags.hpp>
#include <Unreal/NameTypes.hpp>
#include <Unreal/Property/FStructProperty.hpp>
#include <Unreal/Property/FObjectProperty.hpp>
#include <Unreal/Property/FBoolProperty.hpp>

#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace WeatherNative { void Log(const std::string& line); }

namespace WeatherNative::R
{
    using namespace RC::Unreal;

    // An object handle that returns null once the object is gone, unreachable or being destroyed. Checked against the
    // game's object table by index (the slot must still hold this object). Not FWeakObjectPtr: UE4SS's version does
    // not give an object a serial number, so for objects the game never tracked weakly (the sky fogs, the camera
    // manager) it reads as gone at once (core test 2026-12-11: a rescan every frame).
    struct Ref
    {
        UObject* raw = nullptr;
        // A copy of the object's UObjectBase header (flags, internal index), taken while it was valid. GetObjectItem
        // on the copy reads only the index from it, so the check never touches memory the game may have freed.
        alignas(16) uint8_t header[0x30]{};
        Ref() = default;
        explicit Ref(UObject* o) { Set(o); }
        void Set(UObject* o)
        {
            raw = o;
            if (o) std::memcpy(header, o, sizeof(header));
        }
        void Clear() { raw = nullptr; }
        UObject* Get() const
        {
            if (!raw) return nullptr;
            auto* stub = reinterpret_cast<UObject*>(const_cast<uint8_t*>(header));
            FUObjectItem* item = stub->GetObjectItem();
            if (!item || !UObjectArray::IsValid(item, false) || item->GetUObject() != raw) return nullptr;
            return raw;
        }
        bool Same(const UObject* o) const { return raw && raw == o; }
    };

    inline FProperty* FindProperty(UStruct* s, const std::wstring& name)
    {
        if (!s) return nullptr;
        for (FProperty* p : s->ForEachPropertyInChain())
            if (p->GetName() == name) return p;
        return nullptr;
    }

    // A field by path ("Settings.ExposureBias"): the offset of the struct that holds it, and its property.
    struct Field
    {
        int container = -1;          // byte offset of the innermost containing struct from the object start
        FProperty* prop = nullptr;
        bool ok() const { return prop != nullptr && container >= 0; }
    };

    inline Field ResolveSlow(UStruct* cls, const std::wstring& path)
    {
        static std::map<std::pair<UStruct*, std::wstring>, Field> cache;
        auto key = std::make_pair(cls, path);
        if (auto it = cache.find(key); it != cache.end()) return it->second;
        Field f;
        UStruct* s = cls;
        int base = 0;
        size_t start = 0;
        while (true) {
            const size_t dot = path.find(L'.', start);
            const std::wstring part = path.substr(start, dot == std::wstring::npos ? std::wstring::npos : dot - start);
            FProperty* p = FindProperty(s, part);
            if (!p) { f = {}; break; }
            if (dot == std::wstring::npos) { f.container = base; f.prop = p; break; }
            if (!p->IsA<FStructProperty>()) { f = {}; break; }
            base += p->GetOffset_Internal();
            s = static_cast<FStructProperty*>(p)->GetStruct();
            start = dot + 1;
        }
        cache.emplace(key, f);
        return f;
    }

    // Per-call look-ups keyed by (class, the caller's string pointer), the text checked on every hit so a reused
    // pointer can never give another answer: no string is built and no map of strings searched per call (perf pass
    // 2026-12-11: the per-frame writes and calls built two strings and searched a string map each time).
    struct PtrKey
    {
        const void* c; const wchar_t* p;
        bool operator==(const PtrKey& o) const { return c == o.c && p == o.p; }
    };
    struct PtrKeyHash
    {
        size_t operator()(const PtrKey& k) const { return std::hash<const void*>()(k.c) * 1000003u ^ std::hash<const void*>()(k.p); }
    };

    inline Field Resolve(UObject* obj, const wchar_t* path)
    {
        struct Hit { std::wstring text; Field f; };
        static std::unordered_map<PtrKey, Hit, PtrKeyHash> fast;
        if (!obj || !path) return {};
        UStruct* cls = obj->GetClassPrivate();
        if (auto it = fast.find({cls, path}); it != fast.end() && it->second.text == path) return it->second.f;
        const Field f = ResolveSlow(cls, path);
        if (fast.size() > 4096) fast.clear();
        fast.insert_or_assign(PtrKey{cls, path}, Hit{std::wstring(path), f});
        return f;
    }
    inline Field Resolve(UObject* obj, const std::wstring& path)
    {
        if (!obj) return {};
        return ResolveSlow(obj->GetClassPrivate(), path);
    }

    template<class T> T* At(UObject* obj, const wchar_t* path)
    {
        const Field f = Resolve(obj, path);
        if (!f.ok()) return nullptr;
        return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + f.container + f.prop->GetOffset_Internal());
    }
    template<class T> T* At(UObject* obj, const std::wstring& path) { return At<T>(obj, path.c_str()); }

    inline bool GetFloat(UObject* obj, const wchar_t* path, float& out)
    {
        if (auto* v = At<float>(obj, path)) { out = *v; return true; }
        return false;
    }
    inline bool SetFloat(UObject* obj, const wchar_t* path, float value)
    {
        if (auto* v = At<float>(obj, path)) { *v = value; return true; }
        return false;
    }
    inline bool GetBool(UObject* obj, const wchar_t* path, bool& out)
    {
        const Field f = Resolve(obj, path);
        if (!f.ok() || !f.prop->IsA<FBoolProperty>()) return false;
        out = static_cast<FBoolProperty*>(f.prop)->GetPropertyValueInContainer(reinterpret_cast<uint8_t*>(obj) + f.container);
        return true;
    }
    inline bool SetBool(UObject* obj, const wchar_t* path, bool value)
    {
        const Field f = Resolve(obj, path);
        if (!f.ok() || !f.prop->IsA<FBoolProperty>()) return false;
        static_cast<FBoolProperty*>(f.prop)->SetPropertyValueInContainer(reinterpret_cast<uint8_t*>(obj) + f.container, value);
        return true;
    }
    inline UObject** ObjectField(UObject* obj, const wchar_t* path)
    {
        const Field f = Resolve(obj, path);
        if (!f.ok() || !f.prop->IsA<FObjectProperty>()) return nullptr;
        return reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(obj) + f.container + f.prop->GetOffset_Internal());
    }
    inline bool GetFloat(UObject* obj, const std::wstring& path, float& out) { return GetFloat(obj, path.c_str(), out); }
    inline bool SetFloat(UObject* obj, const std::wstring& path, float value) { return SetFloat(obj, path.c_str(), value); }
    inline bool GetBool(UObject* obj, const std::wstring& path, bool& out) { return GetBool(obj, path.c_str(), out); }
    inline bool SetBool(UObject* obj, const std::wstring& path, bool value) { return SetBool(obj, path.c_str(), value); }
    inline UObject** ObjectField(UObject* obj, const std::wstring& path) { return ObjectField(obj, path.c_str()); }

    // ---- Calls with named arguments; parameters not named stay zero (false, 0, null, None) ----
    // Names are the caller's strings (literals): they must live until the call returns.
    struct Arg
    {
        enum Kind { Float, Int, Bool, Object, Name, Vector, Rotator, Byte, Raw } kind;
        const wchar_t* name = nullptr;
        double f = 0;
        int64_t i = 0;
        UObject* o = nullptr;
        float v[3]{};
        const wchar_t* n = nullptr;     // Name: its text
        const uint8_t* raw = nullptr;   // Raw: a struct passed by value or const&, copied whole
        int raw_size = 0;
    };
    inline Arg F(const wchar_t* name, double v) { Arg a{Arg::Float, name}; a.f = v; return a; }
    inline Arg I(const wchar_t* name, int64_t v) { Arg a{Arg::Int, name}; a.i = v; return a; }
    inline Arg B(const wchar_t* name, bool v) { Arg a{Arg::Bool, name}; a.i = v ? 1 : 0; return a; }
    inline Arg O(const wchar_t* name, UObject* v) { Arg a{Arg::Object, name}; a.o = v; return a; }
    inline Arg N(const wchar_t* name, const wchar_t* v) { Arg a{Arg::Name, name}; a.n = v; return a; }
    inline Arg Byte(const wchar_t* name, int v) { Arg a{Arg::Byte, name}; a.i = v; return a; }
    inline Arg V(const wchar_t* name, float x, float y, float z) { Arg a{Arg::Vector, name}; a.v[0] = x; a.v[1] = y; a.v[2] = z; return a; }
    inline Arg Struct(const wchar_t* name, const void* p, int size) { Arg a{Arg::Raw, name}; a.raw = static_cast<const uint8_t*>(p); a.raw_size = size; return a; }
    inline Arg Rot(const wchar_t* name, float p, float y, float r) { Arg a{Arg::Rotator, name}; a.v[0] = p; a.v[1] = y; a.v[2] = r; return a; }

    // A function's parameters, read once: names, offsets, sizes and the return value. Call used to compare every
    // argument with every parameter by name on each call (GetName builds a string from the name table each time),
    // and Result::Param did it again. Checked against the function's size and first property on each use.
    struct ParamInfo { std::wstring name; FProperty* prop; int offset, size; };
    struct FnInfo
    {
        UFunction* fn = nullptr;
        int props_size = -1;
        FProperty* first = nullptr;
        FProperty* ret = nullptr;
        std::vector<ParamInfo> params;
        const ParamInfo* Of(const wchar_t* name) const
        {
            for (const ParamInfo& p : params) if (_wcsicmp(p.name.c_str(), name) == 0) return &p;   // FNames ignore case
            return nullptr;
        }
    };
    inline const FnInfo& InfoOf(UFunction* fn)
    {
        static std::unordered_map<UFunction*, FnInfo> cache;
        FProperty* first = nullptr;
        for (FProperty* p : fn->ForEachProperty()) { first = p; break; }
        const int size = fn->GetPropertiesSize();
        FnInfo& f = cache[fn];
        if (f.fn == fn && f.props_size == size && f.first == first) return f;
        f = FnInfo{};
        f.fn = fn;
        f.props_size = size;
        f.first = first;
        for (FProperty* p : fn->ForEachProperty()) {
            f.params.push_back({p->GetName(), p, p->GetOffset_Internal(), p->GetElementSize()});
            if (p->HasAnyPropertyFlags(CPF_ReturnParm)) f.ret = p;
        }
        return f;
    }

    struct Result
    {
        bool called = false;
        std::string why;
        std::vector<uint8_t> params;
        FProperty* ret = nullptr;
        UFunction* fn = nullptr;
        // A parameter's bytes after the call (out parameters), or null
        const uint8_t* Param(const wchar_t* name, int size) const
        {
            if (!called || !fn) return nullptr;
            const ParamInfo* p = InfoOf(fn).Of(name);
            return (p && p->size == size) ? params.data() + p->offset : nullptr;
        }
        int64_t Int() const
        {
            if (!called || !ret) return 0;
            int64_t v = 0;
            std::memcpy(&v, params.data() + ret->GetOffset_Internal(), std::min<int>(8, ret->GetElementSize()));
            if (ret->GetElementSize() == 4) v = int32_t(v);
            return v;
        }
        UObject* Object() const
        {
            if (!called || !ret || !ret->IsA<FObjectProperty>()) return nullptr;
            return *reinterpret_cast<UObject* const*>(params.data() + ret->GetOffset_Internal());
        }
        float Float() const
        {
            if (!called || !ret) return 0.f;
            return *reinterpret_cast<const float*>(params.data() + ret->GetOffset_Internal());
        }
        float Out(const std::wstring& name, UFunction* fn) const;
        bool Bool() const
        {
            if (!called || !ret) return false;
            if (ret->IsA<FBoolProperty>()) return static_cast<FBoolProperty*>(ret)->GetPropertyValueInContainer(const_cast<uint8_t*>(params.data()));
            return params[ret->GetOffset_Internal()] != 0;
        }
    };

    inline UFunction* FindFunction(UObject* obj, const wchar_t* name)
    {
        struct Hit { std::wstring text; UFunction* fn; };
        static std::unordered_map<PtrKey, Hit, PtrKeyHash> fast;
        static std::map<std::pair<UClass*, std::wstring>, UFunction*> cache;
        if (!obj || !name) return nullptr;
        UClass* cls = obj->GetClassPrivate();
        if (auto it = fast.find({cls, name}); it != fast.end() && it->second.text == name) return it->second.fn;
        auto key = std::make_pair(cls, std::wstring(name));
        UFunction* fn = nullptr;
        if (auto it = cache.find(key); it != cache.end()) fn = it->second;
        else {
            // GetFunctionByNameInChain is not exported by the installed UE4SS; walk the class chain instead (cached).
            for (UFunction* f : cls->ForEachFunctionInChain())
                if (f && f->GetName() == name) { fn = f; break; }
            cache.emplace(key, fn);
        }
        if (fast.size() > 4096) fast.clear();
        fast.insert_or_assign(PtrKey{cls, name}, Hit{std::wstring(name), fn});
        return fn;
    }

    // An FName from text, made once per text (FName's constructor hashes it and searches the name table)
    inline FName CachedName(const wchar_t* text)
    {
        struct Hit { std::wstring text; FName name; };
        static std::unordered_map<const wchar_t*, Hit> cache;
        if (auto it = cache.find(text); it != cache.end() && it->second.text == text) return it->second.name;
        const FName n(text, FNAME_Add);
        if (cache.size() > 1024) cache.clear();
        cache.insert_or_assign(text, Hit{std::wstring(text), n});
        return n;
    }

    // Calls obj.fn(args). The caller must be on the game thread and must have checked obj with a Ref.
    inline Result Call(UObject* obj, const wchar_t* fn_name, std::initializer_list<Arg> args)
    {
        Result r;
        if (!obj) { r.why = "no object"; return r; }
        UFunction* fn = FindFunction(obj, fn_name);
        if (!fn) { r.why = "function not found"; return r; }
        const FnInfo& info = InfoOf(fn);
        r.fn = fn;
        r.params.assign(size_t(std::max(info.props_size, 0)), 0);
        r.ret = info.ret;
        for (const Arg& a : args) {
            const ParamInfo* pi = info.Of(a.name);   // FNames ignore case: LineTraceSingle registers "START"
            if (!pi) {
                const std::wstring an(a.name ? a.name : L"?");
                r.why = "no parameter " + std::string(an.begin(), an.end());
                static int said = 0;   // a wrong name fails the call: say so (a few times), never silently
                if (said++ < 20) WeatherNative::Log("call " + std::string(fn_name, fn_name + wcslen(fn_name)) + " failed: " + r.why);
                return r;
            }
            FProperty* p = pi->prop;
            uint8_t* at = r.params.data() + pi->offset;
            const int size = pi->size;
            switch (a.kind) {
            case Arg::Float: { if (size != 4) { r.why = "size"; return r; } const float f = float(a.f); std::memcpy(at, &f, 4); break; }
            case Arg::Int: { if (size != 4 && size != 8) { r.why = "size"; return r; } std::memcpy(at, &a.i, size); break; }
            case Arg::Byte: { const uint8_t b = uint8_t(a.i); std::memset(at, 0, size); std::memcpy(at, &b, 1); break; }
            case Arg::Bool:
                if (p->IsA<FBoolProperty>()) static_cast<FBoolProperty*>(p)->SetPropertyValueInContainer(r.params.data(), a.i != 0);
                else *at = uint8_t(a.i);
                break;
            case Arg::Object: { if (size != 8) { r.why = "size"; return r; } std::memcpy(at, &a.o, 8); break; }
            case Arg::Name: { if (size != int(sizeof(FName))) { r.why = "size"; return r; } const FName n = CachedName(a.n ? a.n : L"None"); std::memcpy(at, &n, sizeof(FName)); break; }
            case Arg::Raw: { if (size != a.raw_size) { r.why = "size"; return r; } std::memcpy(at, a.raw, size); break; }
            case Arg::Vector: case Arg::Rotator: { if (size != 12) { r.why = "size"; return r; } std::memcpy(at, a.v, 12); break; }
            }
        }
        obj->ProcessEvent(fn, r.params.data());
        r.called = true;
        return r;
    }

    inline float Result::Out(const std::wstring& name, UFunction* fn) const
    {
        if (!called || !fn) return 0.f;
        const ParamInfo* p = InfoOf(fn).Of(name.c_str());
        return p ? *reinterpret_cast<const float*>(params.data() + p->offset) : 0.f;
    }

    inline UObject* Find(const wchar_t* path) { return UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, path); }

    inline std::string Narrow(const std::wstring& w)
    {
        std::string s;
        s.reserve(w.size());
        for (wchar_t c : w) s.push_back(c < 128 ? char(c) : '?');
        return s;
    }
    inline std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
    inline std::string NameOf(UObject* o) { return o ? Narrow(o->GetFullName()) : std::string("-"); }
}
