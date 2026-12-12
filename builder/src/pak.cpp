// Port of build_foliage_test.py find_in_pak/lz4dec, archive.py and pakwrite.py. The bytes written must match the
// Python tools exactly.
#include "pak.hpp"

#include <algorithm>
#include <fstream>

namespace fs = std::filesystem;

namespace {

struct File {
    std::ifstream f;
    uint64_t size = 0;
    explicit File(const fs::path& p) : f(p, std::ios::binary) {
        if (!f) throw Fatal("cannot open " + p.u8string());
        f.seekg(0, std::ios::end);
        size = static_cast<uint64_t>(f.tellg());
    }
    Bytes read(uint64_t off, uint64_t n) {
        if (off > size || n > size - off) throw Fatal("read past the end of the pak (damaged file?)");
        Bytes b(static_cast<size_t>(n));
        f.seekg(static_cast<std::streamoff>(off));
        f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(n));
        if (!f) throw Fatal("read error in the pak");
        return b;
    }
};

void need(const Bytes& b, size_t p, size_t n) {
    if (p > b.size() || n > b.size() - p) throw Fatal("pak index is damaged");
}

// FString: int32 length (negative = UTF-16), then the characters with a NUL; trailing NULs stripped.
std::string fstr(const Bytes& b, size_t& p) {
    need(b, p, 4);
    int32_t n = rd<int32_t>(&b[p]);
    p += 4;
    std::string s;
    if (n < 0) {
        size_t cnt = static_cast<size_t>(-static_cast<int64_t>(n));
        need(b, p, 2 * cnt);
        for (size_t k = 0; k < cnt; ++k) {
            uint16_t c = rd<uint16_t>(&b[p + 2 * k]);
            s += c < 0x80 ? static_cast<char>(c) : '\x7f';  // non-ASCII never equals our ASCII path
        }
        p += 2 * cnt;
    } else {
        need(b, p, static_cast<size_t>(n));
        s.assign(reinterpret_cast<const char*>(&b[p]), static_cast<size_t>(n));
        p += static_cast<size_t>(n);
    }
    while (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

struct Located {
    bool found = false;
    uint64_t off = 0, usize = 0;
};

Located locate(File& f, const std::string& relpath) {
    if (f.size < 300) throw Fatal("not a pak file");
    Bytes tail = f.read(f.size - 300, 300);
    const uint32_t magic = 0x5A6F12E1;
    ptrdiff_t i = -1;
    for (ptrdiff_t k = 300 - 4; k >= 0; --k)
        if (rd<uint32_t>(&tail[k]) == magic) { i = k; break; }
    if (i < 1 || tail[i - 1] != 0) throw Fatal("pak footer not found or index encrypted");
    need(tail, static_cast<size_t>(i), 24);
    uint32_t ver = rd<uint32_t>(&tail[i + 4]);
    int64_t ioff = rd<int64_t>(&tail[i + 8]), isz = rd<int64_t>(&tail[i + 16]);
    if (ver != 11) throw Fatal("unexpected pak version " + std::to_string(ver));
    if (ioff < 0 || isz < 0) throw Fatal("pak index is damaged");
    Bytes idx = f.read(static_cast<uint64_t>(ioff), static_cast<uint64_t>(isz));
    size_t p = 0;
    fstr(idx, p);  // mount point
    p += 12;
    need(idx, p, 4);
    uint32_t has_phi = rd<uint32_t>(&idx[p]);
    p += 4;
    if (has_phi) p += 36;
    need(idx, p, 4);
    if (!rd<uint32_t>(&idx[p])) throw Fatal("pak has no full directory index");
    p += 4;
    need(idx, p, 16);
    int64_t fdoff = rd<int64_t>(&idx[p]), fdsz = rd<int64_t>(&idx[p + 8]);
    p += 36;
    need(idx, p, 4);
    int32_t encsz = rd<int32_t>(&idx[p]);
    if (encsz < 0) throw Fatal("pak index is damaged");
    need(idx, p + 4, static_cast<size_t>(encsz));
    Bytes enc(idx.begin() + p + 4, idx.begin() + p + 4 + encsz);
    if (fdoff < 0 || fdsz < 0) throw Fatal("pak index is damaged");
    Bytes fd = f.read(static_cast<uint64_t>(fdoff), static_cast<uint64_t>(fdsz));
    size_t q = 4;
    need(fd, 0, 4);
    int32_t ndirs = rd<int32_t>(&fd[0]);
    const std::string want = lower(relpath);
    for (int32_t d = 0; d < ndirs; ++d) {
        std::string dn = fstr(fd, q);
        need(fd, q, 4);
        int32_t nf = rd<int32_t>(&fd[q]);
        q += 4;
        for (int32_t k = 0; k < nf; ++k) {
            std::string fn = fstr(fd, q);
            need(fd, q, 4);
            int32_t eo = rd<int32_t>(&fd[q]);
            q += 4;
            std::string full = dn + fn;
            size_t s = full.find_first_not_of('/');
            full = s == std::string::npos ? std::string() : full.substr(s);
            if (lower(full) != want) continue;
            if (eo < 0) throw Fatal("pak index is damaged");
            size_t o = static_cast<size_t>(eo);
            need(enc, o, 4);
            uint32_t v = rd<uint32_t>(&enc[o]);
            o += 4;
            if (((v >> 23) & 0x3f) || ((v >> 22) & 1)) throw Fatal("archive entry is compressed or encrypted");
            Located r;
            r.found = true;
            if ((v >> 31) & 1) { need(enc, o, 4); r.off = rd<uint32_t>(&enc[o]); o += 4; }
            else { need(enc, o, 8); r.off = rd<uint64_t>(&enc[o]); o += 8; }
            if ((v >> 30) & 1) { need(enc, o, 4); r.usize = rd<uint32_t>(&enc[o]); }
            else { need(enc, o, 8); r.usize = rd<uint64_t>(&enc[o]); }
            return r;
        }
    }
    return {};
}

}  // namespace

Bytes find_in_pak(const fs::path& pak, const std::string& relpath) {
    File f(pak);
    Located r = locate(f, relpath);
    if (!r.found) throw Fatal(relpath + " not in " + pak.u8string());
    return f.read(r.off + 53, r.usize);
}

bool pak_holds(const fs::path& pak, const std::string& relpath) {
    try {
        File f(pak);
        return locate(f, relpath).found;
    } catch (const std::exception&) {
        return false;
    }
}

Bytes lz4dec(const uint8_t* src, size_t n) {
    Bytes dst;
    size_t i = 0;
    auto byte = [&](void) -> uint8_t {
        if (i >= n) throw PatchError("lz4: truncated input");
        return src[i++];
    };
    while (i < n) {
        uint8_t t = src[i++];
        size_t ll = t >> 4;
        if (ll == 15) {
            for (;;) {
                uint8_t b = byte();
                ll += b;
                if (b != 255) break;
            }
        }
        size_t take = std::min(ll, n - i);  // Python slicing stops at the end
        dst.insert(dst.end(), src + i, src + i + take);
        i += ll;
        if (i >= n) break;
        size_t off = byte();
        off |= static_cast<size_t>(byte()) << 8;
        size_t ml = t & 15;
        if (ml == 15) {
            for (;;) {
                uint8_t b = byte();
                ml += b;
                if (b != 255) break;
            }
        }
        ml += 4;
        if (off == 0 || off > dst.size()) throw PatchError("lz4: bad match offset");
        size_t st = dst.size() - off;
        for (size_t k = 0; k < ml; ++k) dst.push_back(dst[st + k]);
    }
    return dst;
}

ShaderArchive archive_read(const Bytes& data) {
    ShaderArchive a;
    auto i32 = [&](size_t p) {
        if (p + 4 > data.size()) throw Fatal("shader archive is damaged");
        int32_t v = rd<int32_t>(&data[p]);
        if (v < 0) throw Fatal("shader archive is damaged");
        return static_cast<size_t>(v);
    };
    if (data.size() < 4 || rd<uint32_t>(&data[0]) != 2) throw Fatal("unexpected shader archive version");
    size_t p = 4;
    p += 4 + 20 * i32(p);  // shader map hashes
    p += 4 + 20 * i32(p);  // shader hashes
    p += 4 + 16 * i32(p);  // shader map entries
    size_t n = i32(p);
    a.ent_p = p;
    if (p + 4 + 17 * n > data.size()) throw Fatal("shader archive is damaged");
    a.entries.resize(n);
    for (size_t k = 0; k < n; ++k) {
        const uint8_t* e = &data[p + 4 + 17 * k];
        a.entries[k] = {rd<uint64_t>(e), rd<uint32_t>(e + 8), rd<uint32_t>(e + 12), e[16]};
    }
    p += 4 + 17 * n;
    p += 4 + 16 * i32(p);  // preload entries
    p += 4 + 4 * i32(p);   // shader indices
    if (p > data.size()) throw Fatal("shader archive is damaged");
    a.base = p;
    return a;
}

Bytes archive_build(const Bytes& data, const std::map<size_t, Bytes>& replacements) {
    ShaderArchive a = archive_read(data);
    Bytes code(data.begin() + a.base, data.end());
    std::vector<ShaderEntry> entries = a.entries;
    for (const auto& [idx, blob] : replacements) {  // std::map: sorted by index, as Python's sorted()
        uint64_t off = code.size();
        append(code, blob);
        entries[idx] = {off, static_cast<uint32_t>(blob.size()), static_cast<uint32_t>(blob.size()), entries[idx].freq};
    }
    Bytes out(data.begin(), data.begin() + a.ent_p);
    put<int32_t>(out, static_cast<int32_t>(entries.size()));
    for (const auto& e : entries) {
        put<uint64_t>(out, e.offset);
        put<uint32_t>(out, e.size);
        put<uint32_t>(out, e.usize);
        put<uint8_t>(out, e.freq);
    }
    out.insert(out.end(), data.begin() + a.ent_p + 4 + 17 * entries.size(), data.begin() + a.base);
    append(out, code);
    return out;
}

namespace {

Bytes pfstr(const std::string& s) {
    Bytes b;
    put<int32_t>(b, static_cast<int32_t>(s.size() + 1));
    append(b, s.data(), s.size());
    b.push_back(0);
    return b;
}

uint64_t fnv64_path(const std::string& path, uint64_t seed = 0) {
    uint64_t h = 0xcbf29ce484222325ULL + seed;
    for (char ch : lower(path)) {  // UTF-16LE bytes of an ASCII path: the character, then 0
        uint8_t bytes[2] = {static_cast<uint8_t>(ch), 0};
        for (uint8_t c : bytes) {
            h ^= c;
            h *= 0x100000001b3ULL;
        }
    }
    return h;
}

}  // namespace

Bytes pak_write(const std::string& relpath, const Bytes& data, const std::string& mount) {
    if (data.size() >= (1ULL << 32)) throw Fatal("file too large for this writer");
    Bytes sha = sha1(data);
    Bytes body;
    put<int64_t>(body, 0);
    put<int64_t>(body, static_cast<int64_t>(data.size()));
    put<int64_t>(body, static_cast<int64_t>(data.size()));
    put<uint32_t>(body, 0);
    append(body, sha);
    body.push_back(0);
    put<uint32_t>(body, 0);
    const size_t header_size = body.size();
    const uint64_t index_off = header_size + data.size();

    Bytes enc;
    put<uint32_t>(enc, 0xE0000000u);
    put<uint32_t>(enc, 0);
    put<uint32_t>(enc, static_cast<uint32_t>(data.size()));
    const uint64_t seed = 0;
    Bytes phi;
    put<int32_t>(phi, 1);
    put<uint64_t>(phi, fnv64_path(relpath, seed));
    put<uint32_t>(phi, 0);
    put<uint32_t>(phi, 0);

    std::vector<std::string> parts;
    for (size_t s = 0;;) {
        size_t e = relpath.find('/', s);
        parts.push_back(relpath.substr(s, e == std::string::npos ? std::string::npos : e - s));
        if (e == std::string::npos) break;
        s = e + 1;
    }
    auto joined = [&](size_t k) {
        std::string r;
        for (size_t i = 0; i < k; ++i) r += (i ? "/" : "") + parts[i];
        return r;
    };
    std::vector<std::string> dirs = {"/"};
    for (size_t k = 1; k < parts.size(); ++k) dirs.push_back(joined(k) + "/");
    Bytes fdi;
    put<int32_t>(fdi, static_cast<int32_t>(dirs.size()));
    const std::string filedir = joined(parts.size() - 1) + "/";
    for (const auto& d : dirs) {
        append(fdi, pfstr(d));
        if (d == filedir) {
            put<int32_t>(fdi, 1);
            append(fdi, pfstr(parts.back()));
            put<int32_t>(fdi, 0);
        } else {
            put<int32_t>(fdi, 0);
        }
    }
    auto primary = [&](uint64_t phi_off, uint64_t fdi_off) {
        Bytes b = pfstr(mount);
        put<int32_t>(b, 1);
        put<uint64_t>(b, seed);
        put<uint32_t>(b, 1);
        put<int64_t>(b, static_cast<int64_t>(phi_off));
        put<int64_t>(b, static_cast<int64_t>(phi.size()));
        append(b, sha1(phi));
        put<uint32_t>(b, 1);
        put<int64_t>(b, static_cast<int64_t>(fdi_off));
        put<int64_t>(b, static_cast<int64_t>(fdi.size()));
        append(b, sha1(fdi));
        put<int32_t>(b, static_cast<int32_t>(enc.size()));
        append(b, enc);
        put<int32_t>(b, 0);
        return b;
    };
    const uint64_t phi_off = index_off + primary(0, 0).size();
    const uint64_t fdi_off = phi_off + phi.size();
    Bytes idx = primary(phi_off, fdi_off);
    Bytes footer(17, 0);
    put<uint32_t>(footer, 0x5A6F12E1u);
    put<uint32_t>(footer, 11);
    put<int64_t>(footer, static_cast<int64_t>(index_off));
    put<int64_t>(footer, static_cast<int64_t>(idx.size()));
    append(footer, sha1(idx));
    footer.resize(footer.size() + 160, 0);

    Bytes out;
    out.reserve(index_off + idx.size() + phi.size() + fdi.size() + footer.size());
    append(out, body);
    append(out, data);
    append(out, idx);
    append(out, phi);
    append(out, fdi);
    append(out, footer);
    return out;
}
