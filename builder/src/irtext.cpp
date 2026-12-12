// Port of irparse.py, sway.py (find_paths, fconst) and ground_wet.py check_view_reads.
#include "irtext.hpp"

#include <cstdio>
#include <set>

const std::vector<int>& IR::users_of(const std::string& v) const {
    static const std::vector<int> none;
    auto it = users.find(v);
    return it == users.end() ? none : it->second;
}

int IR::def(const std::string& v) const {
    auto it = defs.find(v);
    if (it == defs.end()) throw PatchError("'" + v + "'");
    return it->second;
}

bool py_space(char c) {
    // str.isspace() / re \s on ASCII: space, \t \n \v \f \r and the separators \x1c-\x1f
    return c == ' ' || (c >= '\t' && c <= '\r') || (c >= '\x1c' && c <= '\x1f');
}

std::string py_strip(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && py_space(s[a])) ++a;
    while (b > a && py_space(s[b - 1])) --b;
    return std::string(s.substr(a, b - a));
}

std::string py_lstrip(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && py_space(s[a])) ++a;
    return std::string(s.substr(a));
}

Lines split_lines(const std::string& text) {
    Lines out;
    size_t s = 0;
    for (;;) {
        size_t e = text.find('\n', s);
        if (e == std::string::npos) {
            out.push_back(text.substr(s));
            return out;
        }
        out.push_back(text.substr(s, e - s));
        s = e + 1;
    }
}

std::string join_lines(const Lines& lines) {
    size_t n = 0;
    for (const auto& l : lines) n += l.size() + 1;
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) out += '\n';
        out += lines[i];
    }
    return out;
}

std::string replace_first(const std::string& s, const std::string& old, const std::string& neu) {
    size_t p = s.find(old);
    if (p == std::string::npos) return s;
    return s.substr(0, p) + neu + s.substr(p + old.size());
}

std::string code_of(const std::string& line) {
    if (starts_with(py_lstrip(line), ";")) return {};
    size_t p = line.find(';');
    return p == std::string::npos ? line : line.substr(0, p);
}

bool rx_match(std::string_view s, size_t pos, std::string_view pat, std::vector<std::string>* caps, size_t* end) {
    size_t i = pos, k = 0;
    const size_t n = s.size();
    auto cap = [&](size_t a, size_t b) {
        if (caps) caps->emplace_back(s.substr(a, b - a));
    };
    auto name_end = [&](size_t a) -> size_t {  // %[\w.]+ starting at a; returns a when no match
        if (a >= n || s[a] != '%') return a;
        size_t j = a + 1;
        while (j < n && (is_word(s[j]) || s[j] == '.')) ++j;
        return j == a + 1 ? a : j;
    };
    while (k < pat.size()) {
        char c = pat[k];
        if (c != '`' || k + 1 >= pat.size()) {
            if (i >= n || s[i] != c) return false;
            ++i;
            ++k;
            continue;
        }
        char t = pat[k + 1];
        k += 2;
        size_t j = i;
        switch (t) {
        case 's':
            while (j < n && py_space(s[j])) ++j;
            if (j == i) return false;
            break;
        case 'n':
        case 'N':
            j = name_end(i);
            if (j == i) return false;
            if (t == 'n') cap(i, j);
            break;
        case 'D':
            while (j < n && is_digit(s[j])) ++j;
            if (j == i) return false;
            cap(i, j);
            break;
        case 'd':
            if (i >= n || !is_digit(s[i])) return false;
            j = i + 1;
            cap(i, j);
            break;
        case 'o':
            j = name_end(i);
            if (j == i) {
                while (j < n && (is_word(s[j]) || s[j] == '.' || s[j] == '-' || s[j] == '+')) ++j;
                if (j == i) return false;
            }
            cap(i, j);
            break;
        case 't':
            if (s.substr(i, 3) != "f32" && s.substr(i, 3) != "i32") return false;
            j = i + 3;
            break;
        case 'f':
            if (s.substr(i, 5) == "fast ") j = i + 5;
            break;
        case 'p':
            while (j < n && s[j] != ')') ++j;
            if (j == i) return false;
            cap(i, j);
            break;
        case 'w':
            while (j < n && is_word(s[j])) ++j;
            if (j == i) return false;
            break;
        case '$':
            if (i != n) return false;
            break;
        default:
            throw std::logic_error("bad pattern");
        }
        i = j;
    }
    if (end) *end = i;
    return true;
}

bool rx_search(std::string_view s, std::string_view pat, std::vector<std::string>* caps, size_t start, size_t* mpos,
               size_t* mend) {
    size_t lit = pat.find('`');
    std::string_view prefix = pat.substr(0, lit);
    for (size_t pos = start; pos <= s.size();) {
        if (!prefix.empty()) {
            pos = s.find(prefix, pos);
            if (pos == std::string_view::npos) return false;
        }
        if (caps) caps->clear();
        size_t e = 0;
        if (rx_match(s, pos, pat, caps, &e)) {
            if (mpos) *mpos = pos;
            if (mend) *mend = e;
            return true;
        }
        ++pos;
    }
    return false;
}

IR parse(const std::string& text) {
    IR ir;
    ir.lines = split_lines(text);
    std::vector<std::string> caps;
    for (int i = 0; i < static_cast<int>(ir.lines.size()); ++i) {
        const std::string code = code_of(ir.lines[i]);
        std::string_view rhs = code;
        caps.clear();
        size_t e = 0;
        if (rx_match(code, 0, "`s`n = ", &caps, &e)) {
            ir.defs[caps[0]] = i;
            rhs = std::string_view(code).substr(e);
        }
        // TOK.findall(r'%[\w.]+')
        for (size_t p = 0; p < rhs.size();) {
            if (rhs[p] == '%' && p + 1 < rhs.size() && (is_word(rhs[p + 1]) || rhs[p + 1] == '.')) {
                size_t j = p + 1;
                while (j < rhs.size() && (is_word(rhs[j]) || rhs[j] == '.')) ++j;
                std::string t(rhs.substr(p, j - p));
                if (!starts_with(t, "%dx.")) ir.users[t].push_back(i);
                p = j;
            } else {
                ++p;
            }
        }
    }
    return ir;
}

std::string view_handle(const Lines& lines) {
    for (const auto& l : lines)
        if (contains(l, "annotateHandle") && contains(l, "i32 13, i32 4788 }")) return py_strip(l.substr(0, l.find('=')));
    return {};
}

std::vector<std::string> cbload(const Lines& lines, const std::string& h, int reg) {
    std::vector<std::string> res;
    const std::string key = "%dx.types.Handle " + h + ", i32 " + std::to_string(reg) + ")";
    for (const auto& l : lines)
        if (contains(l, "@dx.op.cbufferLoadLegacy") && contains(l, key)) res.push_back(py_strip(l.substr(0, l.find('='))));
    return res;
}

static long long to_ll(const std::string& d) {
    long long v = 0;
    for (char c : d) {
        v = v * 10 + (c - '0');
        if (v > (1LL << 40)) return v;  // far beyond any register or index here
    }
    return v;
}

std::map<int, std::string> extracts(const IR& ir, const std::string& v) {
    std::map<int, std::string> out;
    std::vector<std::string> caps;
    const std::string pat = "`s`n = extractvalue %dx.types.CBufRet.f32 " + v + ", `D";
    for (int i : ir.users_of(v)) {
        caps.clear();
        if (rx_match(ir.lines[i], 0, pat, &caps)) out[static_cast<int>(to_ll(caps[1]))] = caps[0];
    }
    return out;
}

std::string fc(double x) {
    float f = static_cast<float>(x);
    double d = f;
    uint64_t bits;
    std::memcpy(&bits, &d, 8);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(bits));
    return buf;
}

std::string i32c(uint32_t u) { return std::to_string(static_cast<int32_t>(u)); }

namespace {
struct Fadd {
    std::string d, a, b;
};
bool operands_fadd(const std::string& line, Fadd& f) {
    std::string code = line.substr(0, line.find(';'));
    std::vector<std::string> caps;
    if (!rx_match(code, 0, "`s`n = fadd `ffloat `o, `o", &caps)) return false;
    f = {caps[0], caps[1], caps[2]};
    return true;
}
}  // namespace

std::vector<PosPath> find_paths(const IR& ir, const std::string& V, int reg) {
    std::vector<PosPath> paths;
    const std::string r = std::to_string(reg);
    for (const auto& L : cbload(ir.lines, V, reg)) {
        auto e = extracts(ir, L);
        if (!e.count(0) || !e.count(1) || !e.count(2)) throw PatchError("reg " + r + " load " + L + " lacks xyz extracts");
        PosPath p;
        p.L = L;
        for (int k = 0; k < 3; ++k) {
            const std::string ks = std::to_string(k);
            const auto& us = ir.users_of(e[k]);
            if (us.size() != 1)
                throw PatchError("reg " + r + " ext " + ks + " has " + std::to_string(us.size()) + " users");
            Fadd fa;
            if (!operands_fadd(ir.lines[us[0]], fa))
                throw PatchError("reg " + r + " ext " + ks + " user not fadd: " + ir.lines[us[0]].substr(0, 120));
            p.inst[k] = fa.a == e[k] ? fa.b : fa.a;
            const auto& us2 = ir.users_of(fa.d);
            if (us2.size() != 1) throw PatchError("u" + ks + " has " + std::to_string(us2.size()) + " users");
            Fadd fb;
            if (!operands_fadd(ir.lines[us2[0]], fb))
                throw PatchError("u" + ks + " user not fadd: " + ir.lines[us2[0]].substr(0, 120));
            p.rot[k] = fb.a == fa.d ? fb.b : fb.a;
            p.tw[k] = fb.d;
        }
        paths.push_back(p);
    }
    return paths;
}

int check_view_reads(const IR& ir, const std::vector<int>& words, std::string V) {
    if (V.empty()) V = view_handle(ir.lines);
    if (V.empty()) return 0;
    std::set<std::pair<int, int>> ours;
    std::set<int> regs;
    for (int o : words) {
        ours.insert({o / 16, (o % 16) / 4});
        regs.insert(o / 16);
    }
    int n = 0;
    std::vector<std::string> caps, c2;
    const std::string pat =
        "`s`n = call %dx.types.CBufRet.`t @dx.op.cbufferLoadLegacy.`t(i32 59, %dx.types.Handle " + V + ", i32 `D)";
    for (const auto& l : ir.lines) {
        caps.clear();
        if (!rx_match(l, 0, pat, &caps)) continue;
        const int reg = static_cast<int>(to_ll(caps[1]));
        const std::string ev = "extractvalue %dx.types.CBufRet.`t " + caps[0] + ", `d";
        for (int ui : ir.users_of(caps[0])) {
            const std::string& line = ir.lines[ui];
            size_t start = 0, mp = 0, me = 0;
            while (start <= line.size() && rx_search(line, ev, &c2, start, &mp, &me)) {
                ++n;
                const int comp = c2[0][0] - '0';
                if (regs.count(reg) && ours.count({reg, comp}))
                    throw PatchError("vanilla shader reads View word reg " + std::to_string(reg) + "." + c2[0]);
                start = me > mp ? me : mp + 1;
            }
        }
    }
    return n;
}
