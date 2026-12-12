// Port of bend.py (build E: procedural wind bend for plants the native helper has tagged). The emitted text must
// match the Python tool byte for byte; see bend.py for the formula and the contract with the helper.
#include "patchers.hpp"

#include <algorithm>
#include <set>

namespace {

constexpr uint32_t MAGIC = 0x574E4421;
constexpr uint32_t KEY = 0x9E1A57C3, M1 = 0x9E3779B1, M2 = 0x85EBCA6B;  // tagref.py
const double F[4] = {0.55, 0.42, 0.30, 0.22};
constexpr double DEF_DX = 0.8, DEF_DY = 0.6;
const char* const PARAMS[17] = {"a0", "a1", "a2", "a3", "kns", "knt", "lean", "gamp", "glen",
                                "gspd", "oamp", "ofrq", "famp", "ffrq", "sprd", "mxl", "cg"};
const int PARAM_OFFSETS[17] = {0xBE4, 0xBE8, 0xBEC, 0xF94, 0xF98, 0xF9C, 0x1244, 0x1248, 0x124C,
                               0xC28, 0xC2C, 0xF68, 0xF6C, 0x1038, 0x103C, 0x1268, 0x126C};

std::string I(long long v) { return std::to_string(v); }

Lines hash_block(const std::string& Q, const std::vector<std::string>& qb, const std::vector<std::string>& pb) {
    Lines c;
    std::vector<std::string> words;
    for (size_t i = 0; i < qb.size(); ++i) {
        c.push_back("  " + Q + "qm" + I(i) + " = and i32 " + qb[i] + ", -256");
        words.push_back(Q + "qm" + I(i));
    }
    words.insert(words.end(), pb.begin(), pb.end());
    std::string h;
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string n = I(i);
        if (h.empty()) c.push_back("  " + Q + "x" + n + " = xor i32 " + words[i] + ", " + i32c(KEY));
        else c.push_back("  " + Q + "x" + n + " = xor i32 " + h + ", " + words[i]);
        c.push_back("  " + Q + "m" + n + " = mul i32 " + Q + "x" + n + ", " + i32c(M1));
        c.push_back("  " + Q + "r" + n + " = lshr i32 " + Q + "m" + n + ", 16");
        c.push_back("  " + Q + "h" + n + " = xor i32 " + Q + "m" + n + ", " + Q + "r" + n);
        h = Q + "h" + n;
    }
    c.push_back("  " + Q + "f1 = lshr i32 " + h + ", 13");
    c.push_back("  " + Q + "f2 = xor i32 " + h + ", " + Q + "f1");
    c.push_back("  " + Q + "f3 = mul i32 " + Q + "f2, " + i32c(M2));
    c.push_back("  " + Q + "f4 = lshr i32 " + Q + "f3, 16");
    c.push_back("  " + Q + "H = xor i32 " + Q + "f3, " + Q + "f4");
    for (size_t i = 0; i < qb.size(); ++i) {
        c.push_back("  " + Q + "b" + I(i) + " = and i32 " + qb[i] + ", 255");
        if (i) c.push_back("  " + Q + "sh" + I(i) + " = shl i32 " + Q + "b" + I(i) + ", " + I(8 * i));
    }
    c.push_back("  " + Q + "p01 = or i32 " + Q + "b0, " + Q + "sh1");
    c.push_back("  " + Q + "p012 = or i32 " + Q + "p01, " + Q + "sh2");
    c.push_back("  " + Q + "P = or i32 " + Q + "p012, " + Q + "sh3");
    c.push_back("  " + Q + "cls = xor i32 " + Q + "P, " + Q + "H");
    c.push_back("  " + Q + "tag = icmp ult i32 " + Q + "cls, 4");
    return c;
}

Lines wind_block(const std::string& Q, const std::string& V, const std::string& prec) {
    const std::string cbl = " = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle " + V + ", i32 ";
    Lines c = {
        "  " + Q + "c165" + cbl + "165)",
        "  " + Q + "c176" + cbl + "176)",
        "  " + Q + "c173" + cbl + "173)",
        "  " + Q + "mg = extractvalue %dx.types.CBufRet.f32 " + Q + "c165, 1",
        "  " + Q + "mgi = bitcast float " + Q + "mg to i32",
        "  " + Q + "ok = icmp eq i32 " + Q + "mgi, " + I(MAGIC),
        "  " + Q + "en = and i1 " + Q + "ok, " + Q + "tag",
        "  " + Q + "s0 = extractvalue %dx.types.CBufRet.f32 " + Q + "c165, 2",
        "  " + Q + "s1 = call float @dx.op.unary.f32(i32 7, float " + Q + "s0)",
        "  " + Q + "s = select i1 " + Q + "en, float " + Q + "s1, float 0.000000e+00",
        "  " + Q + "ck = extractvalue %dx.types.CBufRet.f32 " + Q + "c165, 3",
        "  " + Q + "dx0 = extractvalue %dx.types.CBufRet.f32 " + Q + "c176, 1",
        "  " + Q + "dy0 = extractvalue %dx.types.CBufRet.f32 " + Q + "c176, 2",
        "  " + Q + "gu0 = extractvalue %dx.types.CBufRet.f32 " + Q + "c176, 3",
        "  " + Q + "gu = call float @dx.op.unary.f32(i32 7, float " + Q + "gu0)",
        "  " + Q + "ax = call float @dx.op.unary.f32(i32 6, float " + Q + "dx0)",
        "  " + Q + "ay = call float @dx.op.unary.f32(i32 6, float " + Q + "dy0)",
        "  " + Q + "am = fadd float " + Q + "ax, " + Q + "ay" + prec,
        "  " + Q + "dv0 = fcmp olt float " + Q + "am, 4.000000e+00",
        "  " + Q + "dv1 = fcmp ogt float " + Q + "am, " + fc(1e-3),
        "  " + Q + "dv = and i1 " + Q + "dv0, " + Q + "dv1",
        "  " + Q + "dx1 = select i1 " + Q + "dv, float " + Q + "dx0, float " + fc(DEF_DX),
        "  " + Q + "dy1 = select i1 " + Q + "dv, float " + Q + "dy0, float " + fc(DEF_DY),
        "  " + Q + "dd0 = fmul float " + Q + "dx1, " + Q + "dx1" + prec,
        "  " + Q + "dd1 = fmul float " + Q + "dy1, " + Q + "dy1" + prec,
        "  " + Q + "dd = fadd float " + Q + "dd0, " + Q + "dd1" + prec,
        "  " + Q + "rn = call float @dx.op.unary.f32(i32 25, float " + Q + "dd)",
        "  " + Q + "dxn = fmul float " + Q + "dx1, " + Q + "rn" + prec,
        "  " + Q + "dyn = fmul float " + Q + "dy1, " + Q + "rn" + prec,
        "  " + Q + "et = extractvalue %dx.types.CBufRet.f32 " + Q + "c173, 1",
        "  " + Q + "pt = extractvalue %dx.types.CBufRet.f32 " + Q + "c173, 2",
        "  " + Q + "sp0 = fmul float " + Q + "s, " + Q + "cg" + prec,
        "  " + Q + "sp = fadd float " + Q + "sp0, 1.000000e+00" + prec,
        "  " + Q + "k0 = fcmp oge float " + Q + "ck, 0.000000e+00",
        "  " + Q + "k1 = fcmp olt float " + Q + "ck, " + fc(1.0e7),
        "  " + Q + "cv = and i1 " + Q + "k0, " + Q + "k1",
        "  " + Q + "dt0 = fsub float " + Q + "et, " + Q + "pt" + prec,
        "  " + Q + "dt = fmul float " + Q + "dt0, " + Q + "sp" + prec,
        "  " + Q + "tp0 = fsub float " + Q + "ck, " + Q + "dt" + prec,
        "  " + Q + "tp1c = fcmp ogt float " + Q + "tp0, 0.000000e+00",
        "  " + Q + "tp1 = select i1 " + Q + "tp1c, float " + Q + "tp0, float 0.000000e+00",
        "  " + Q + "etc = fmul float " + Q + "et, " + Q + "sp" + prec,
        "  " + Q + "ptc = fmul float " + Q + "pt, " + Q + "sp" + prec,
        "  " + Q + "tc = select i1 " + Q + "cv, float " + Q + "ck, float " + Q + "etc",
        "  " + Q + "tp = select i1 " + Q + "cv, float " + Q + "tp1, float " + Q + "ptc",
    };
    // tuning parameters from View padding, loaded after the strength select (before their first use)
    Lines pl;
    std::set<int> regs;
    for (int o : PARAM_OFFSETS) regs.insert(o / 16);
    for (int r : regs) pl.push_back("  " + Q + "c" + I(r) + cbl + I(r) + ")");
    for (int k = 0; k < 17; ++k)
        pl.push_back("  " + Q + PARAMS[k] + " = extractvalue %dx.types.CBufRet.f32 " + Q + "c" + I(PARAM_OFFSETS[k] / 16) +
                     ", " + I((PARAM_OFFSETS[k] % 16) / 4));
    const std::string sel = "  " + Q + "s = select";
    auto at = std::find_if(c.begin(), c.end(), [&](const std::string& l) { return starts_with(l, sel); });
    c.insert(at + 1, pl.begin(), pl.end());
    // class constants: gain from the parameters, main sway frequency from the table
    const std::vector<std::pair<std::string, std::vector<std::string>>> tabs = {
        {"A", {Q + "a0", Q + "a1", Q + "a2", Q + "a3"}}, {"F", {fc(F[0]), fc(F[1]), fc(F[2]), fc(F[3])}}};
    for (const auto& [nm, tab] : tabs) {
        c.push_back("  " + Q + nm + "c0 = icmp eq i32 " + Q + "cls, 0");
        c.push_back("  " + Q + nm + "c1 = icmp eq i32 " + Q + "cls, 1");
        c.push_back("  " + Q + nm + "c2 = icmp eq i32 " + Q + "cls, 2");
        c.push_back("  " + Q + nm + "v2 = select i1 " + Q + nm + "c2, float " + tab[2] + ", float " + tab[3]);
        c.push_back("  " + Q + nm + "v1 = select i1 " + Q + nm + "c1, float " + tab[1] + ", float " + Q + nm + "v2");
        c.push_back("  " + Q + nm + " = select i1 " + Q + nm + "c0, float " + tab[0] + ", float " + Q + nm + "v1");
    }
    c.push_back("  " + Q + "knc = icmp uge i32 " + Q + "cls, 2");
    c.push_back("  " + Q + "kn0 = select i1 " + Q + "knc, float " + Q + "knt, float " + Q + "kns");
    c.push_back("  " + Q + "knl = fcmp olt float " + Q + "kn0, 1.000000e+01");
    c.push_back("  " + Q + "kn = select i1 " + Q + "knl, float 1.000000e+01, float " + Q + "kn0");
    c.push_back("  " + Q + "gll = fcmp olt float " + Q + "glen, 5.000000e+02");
    c.push_back("  " + Q + "glc = select i1 " + Q + "gll, float 5.000000e+02, float " + Q + "glen");
    c.push_back("  " + Q + "il = fdiv float 1.000000e+00, " + Q + "glc" + prec);
    return c;
}

Lines bend_block(const std::string& P, const std::string& Q, const std::string& t, const std::string& h,
                 const std::string& px, const std::string& py, const std::string& prec) {
    const std::string tau = fc(6.2831853);
    return {
        "  " + P + "d0 = fmul float " + px + ", " + Q + "dxn" + prec,
        "  " + P + "d1 = fmul float " + py + ", " + Q + "dyn" + prec,
        "  " + P + "d = fadd float " + P + "d0, " + P + "d1" + prec,
        "  " + P + "vt = fmul float " + Q + "gspd, " + t + prec,
        "  " + P + "e0 = fsub float " + P + "d, " + P + "vt" + prec,
        "  " + P + "e1 = fmul float " + P + "e0, " + Q + "il" + prec,
        "  " + P + "e2 = call float @dx.op.unary.f32(i32 22, float " + P + "e1)",
        "  " + P + "e3 = fmul float " + P + "e2, " + tau + prec,
        "  " + P + "e4 = call float @dx.op.unary.f32(i32 13, float " + P + "e3)",
        "  " + P + "e5 = fmul float " + P + "e4, 5.000000e-01" + prec,
        "  " + P + "e6 = fadd float " + P + "e5, 5.000000e-01" + prec,
        "  " + P + "g1 = fmul float " + P + "e6, " + P + "e6" + prec,
        "  " + P + "k0 = fmul float " + P + "d, " + fc(0.43) + prec,
        "  " + P + "k1 = fmul float " + P + "vt, " + fc(0.71) + prec,
        "  " + P + "k2 = fsub float " + P + "k0, " + P + "k1" + prec,
        "  " + P + "k3 = fmul float " + P + "k2, " + Q + "il" + prec,
        "  " + P + "k4 = fadd float " + P + "k3, " + fc(0.37) + prec,
        "  " + P + "k5 = call float @dx.op.unary.f32(i32 22, float " + P + "k4)",
        "  " + P + "k6 = fmul float " + P + "k5, " + tau + prec,
        "  " + P + "k7 = call float @dx.op.unary.f32(i32 13, float " + P + "k6)",
        "  " + P + "k8 = fmul float " + P + "k7, 5.000000e-01" + prec,
        "  " + P + "k9 = fadd float " + P + "k8, 5.000000e-01" + prec,
        "  " + P + "g2 = fmul float " + P + "k9, " + P + "k9" + prec,
        "  " + P + "G0 = fmul float " + P + "g1, " + fc(0.65) + prec,
        "  " + P + "G1 = fmul float " + P + "g2, " + fc(0.35) + prec,
        "  " + P + "G = fadd float " + P + "G0, " + P + "G1" + prec,
        "  " + P + "w0 = fmul float " + Q + "gamp, " + Q + "gu" + prec,
        "  " + P + "w1 = fmul float " + P + "w0, " + P + "G" + prec,
        "  " + P + "w2 = fadd float " + P + "w1, " + Q + "lean" + prec,
        "  " + P + "W = fmul float " + Q + "s, " + P + "w2" + prec,
        "  " + P + "r0 = fmul float " + px + ", " + fc(0.00123) + prec,
        "  " + P + "r1 = fmul float " + py + ", " + fc(0.00177) + prec,
        "  " + P + "r2 = fadd float " + P + "r0, " + P + "r1" + prec,
        "  " + P + "r = call float @dx.op.unary.f32(i32 22, float " + P + "r2)",
        "  " + P + "q0 = fmul float " + P + "d, " + Q + "il" + prec,
        "  " + P + "q1 = fmul float " + P + "q0, 5.000000e-01" + prec,
        "  " + P + "q2 = fmul float " + P + "r, " + Q + "sprd" + prec,
        "  " + P + "q3 = fmul float " + Q + "F, " + Q + "ofrq" + prec,
        "  " + P + "q4 = fmul float " + P + "q3, " + t + prec,
        "  " + P + "q5 = fadd float " + P + "q4, " + P + "q1" + prec,
        "  " + P + "q6 = fadd float " + P + "q5, " + P + "q2" + prec,
        "  " + P + "q7 = call float @dx.op.unary.f32(i32 22, float " + P + "q6)",
        "  " + P + "q8 = fmul float " + P + "q7, " + tau + prec,
        "  " + P + "q9 = call float @dx.op.unary.f32(i32 13, float " + P + "q8)",
        "  " + P + "osc = fmul float " + P + "q9, " + Q + "oamp" + prec,
        "  " + P + "hc = fcmp fast ogt float " + h + ", 0.000000e+00",
        "  " + P + "h = select i1 " + P + "hc, float " + h + ", float 0.000000e+00",
        "  " + P + "b0 = fmul float " + P + "h, " + P + "h" + prec,
        "  " + P + "b1 = fadd float " + P + "h, " + Q + "kn" + prec,
        "  " + P + "b2 = fdiv float " + P + "b0, " + P + "b1" + prec,
        "  " + P + "base = fmul float " + P + "b2, " + Q + "A" + prec,
        "  " + P + "f0 = fmul float " + Q + "ffrq, " + t + prec,
        "  " + P + "f1 = fmul float " + P + "r, " + fc(3.1) + prec,
        "  " + P + "f2 = fadd float " + P + "f0, " + P + "f1" + prec,
        "  " + P + "f3 = call float @dx.op.unary.f32(i32 22, float " + P + "f2)",
        "  " + P + "f4 = fmul float " + P + "f3, " + tau + prec,
        "  " + P + "f5 = call float @dx.op.unary.f32(i32 13, float " + P + "f4)",
        "  " + P + "f6 = fadd float " + P + "h, " + fc(300.0) + prec,
        "  " + P + "f7 = fdiv float " + P + "h, " + P + "f6" + prec,
        "  " + P + "f8 = fmul float " + P + "f5, " + P + "f7" + prec,
        "  " + P + "f9 = fmul float " + P + "f8, " + Q + "famp" + prec,
        "  " + P + "fl = fmul float " + P + "f9, " + Q + "s" + prec,
        "  " + P + "m0 = fadd float " + P + "osc, 1.000000e+00" + prec,
        "  " + P + "m1 = fmul float " + P + "W, " + P + "m0" + prec,
        "  " + P + "m2 = fadd float " + P + "m1, " + P + "fl" + prec,
        "  " + P + "b3 = fmul float " + P + "base, " + P + "m2" + prec,
        "  " + P + "lim = fmul float " + P + "h, " + Q + "mxl" + prec,
        "  " + P + "nlim = fsub float 0.000000e+00, " + P + "lim" + prec,
        "  " + P + "c0 = fcmp fast olt float " + P + "b3, " + P + "lim",
        "  " + P + "b4 = select i1 " + P + "c0, float " + P + "b3, float " + P + "lim",
        "  " + P + "c1 = fcmp fast ogt float " + P + "b4, " + P + "nlim",
        "  " + P + "b5 = select i1 " + P + "c1, float " + P + "b4, float " + P + "nlim",
        "  " + P + "b = select i1 " + Q + "en, float " + P + "b5, float 0.000000e+00",
        "  " + P + "ox = fmul float " + Q + "dxn, " + P + "b" + prec,
        "  " + P + "oy = fmul float " + Q + "dyn, " + P + "b" + prec,
        "  " + P + "z0 = fmul float " + P + "b, " + P + "b" + prec,
        "  " + P + "z1 = fadd float " + P + "h, 1.000000e+01" + prec,
        "  " + P + "z2 = fmul float " + P + "z1, 2.000000e+00" + prec,
        "  " + P + "z3 = fdiv float " + P + "z0, " + P + "z2" + prec,
        "  " + P + "oz = fsub float 0.000000e+00, " + P + "z3" + prec,
    };
}

bool word_start(const std::string& l) { return !l.empty() && is_word(l[0]); }

// re.sub(re.escape(old) + r'(?![\w.])', new, s)
std::string sub_name(const std::string& s, const std::string& old, const std::string& neu) {
    std::string out;
    size_t p = 0;
    for (;;) {
        size_t q = s.find(old, p);
        while (q != std::string::npos) {
            size_t e = q + old.size();
            if (e >= s.size() || !(is_word(s[e]) || s[e] == '.')) break;
            q = s.find(old, q + 1);
        }
        if (q == std::string::npos) {
            out.append(s, p, std::string::npos);
            return out;
        }
        out.append(s, p, q - p);
        out += neu;
        p = q + old.size();
    }
}

// Python: code, sep, cmt = line.partition(';') unless the line is a comment line; the code part is rewritten.
void rewrite_code(std::string& line, const std::string& old, const std::string& neu) {
    if (starts_with(py_lstrip(line), ";")) {
        line = sub_name(line, old, neu);
        return;
    }
    size_t p = line.find(';');
    if (p == std::string::npos) line = sub_name(line, old, neu);
    else line = sub_name(line.substr(0, p), old, neu) + line.substr(p);
}

}  // namespace

std::pair<std::string, std::string> bend_patch(const std::string& text) {
    IR ir = parse(text);
    const Lines& lines = ir.lines;
    const std::string V = view_handle(lines);
    if (V.empty()) throw PatchError("no View cbuffer");
    // Fail closed if the vanilla shader reads any View word we write (they must be padding).
    std::set<std::pair<int, int>> ours;
    for (int o : PARAM_OFFSETS) ours.insert({o / 16, (o % 16) / 4});
    for (auto rc : {std::pair{165, 1}, {165, 2}, {165, 3}, {176, 1}, {176, 2}, {176, 3}}) ours.insert(rc);
    std::vector<std::string> caps, c2;
    const std::string cbpat = "`s`n = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle " + V + ", i32 `D)";
    for (const auto& l : lines) {
        caps.clear();
        if (!rx_match(l, 0, cbpat, &caps)) continue;
        const int reg = std::stoi(caps[1].size() > 9 ? std::string("999999999") : caps[1]);
        if (std::none_of(ours.begin(), ours.end(), [&](const auto& rc) { return rc.first == reg; })) continue;
        for (int ui : ir.users_of(caps[0])) {
            if (rx_search(lines[ui], "extractvalue %dx.types.CBufRet.f32 " + caps[0] + ", `d", &c2) &&
                ours.count({reg, c2[0][0] - '0'}))
                throw PatchError("vanilla shader reads View word reg " + caps[1] + "." + c2[0]);
        }
    }
    std::string prec;
    if (rx_search(text, "!dx.precise !`D", &caps)) prec = ", !dx.precise !" + caps[0];

    struct CP {
        int line;
        std::string v, h, idx;
    };
    std::vector<CP> cps;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        caps.clear();
        if (!rx_match(lines[i], 0,
                      "`s`n = call %dx.types.ResRet.f32 @dx.op.rawBufferLoad.f32(i32 139, %dx.types.Handle `n, i32 `n, i32 4, i8 7, i32 4)",
                      &caps))
            continue;
        const std::string& h = caps[1];
        if (ir.has_def(h) && contains(lines[ir.def(h)], "i32 524, i32 32 }")) cps.push_back({i, caps[0], h, caps[2]});
    }
    if (cps.empty()) throw PatchError("no control point position load");
    std::vector<std::pair<int, PosPath>> plans;
    for (int reg : {78, 129})
        for (auto& p : find_paths(ir, V, reg)) plans.emplace_back(reg, p);
    if (plans.empty()) throw PatchError("no PreViewTranslation paths");

    auto derives = [&](const std::string& v, const std::string& target, int depth = 12) {
        std::set<std::string> seen;
        std::vector<std::pair<std::string, int>> stack = {{v, 0}};
        while (!stack.empty()) {
            auto [x, d] = stack.back();
            stack.pop_back();
            if (x == target) return true;
            if (seen.count(x) || d > depth || !ir.has_def(x)) continue;
            seen.insert(x);
            const std::string code = lines[ir.def(x)].substr(0, lines[ir.def(x)].find(';'));
            size_t eq = code.find('=');
            if (eq == std::string::npos) throw PatchError("list index out of range");
            const std::string body = code.substr(eq + 1);
            for (size_t p = 0; p < body.size();) {
                if (body[p] == '%' && p + 1 < body.size() && (is_word(body[p + 1]) || body[p + 1] == '.')) {
                    size_t j = p + 1;
                    while (j < body.size() && (is_word(body[j]) || body[j] == '.')) ++j;
                    std::string o = body.substr(p, j - p);
                    if (!starts_with(o, "%dx")) stack.emplace_back(o, d + 1);
                    p = j;
                } else {
                    ++p;
                }
            }
        }
        return false;
    };

    std::map<int, Lines> after;
    struct Rep {
        int at;
        std::string old, neu;
    };
    std::vector<Rep> replace;
    std::map<int, std::string> done_cp;
    for (size_t n = 0; n < plans.size(); ++n) {
        const int reg = plans[n].first;
        const PosPath& pp = plans[n].second;
        std::vector<const CP*> src;
        for (const auto& c : cps)
            if (derives(pp.inst[2], c.v)) src.push_back(&c);
        if (src.size() != 1) throw PatchError("instance position source ambiguous (" + std::to_string(src.size()) + ")");
        const CP& cp = *src[0];
        if (!done_cp.count(cp.line)) {
            const std::string Q = "%we" + std::to_string(done_cp.size()) + "_";
            done_cp[cp.line] = Q;
            Lines code = {
                "  " + Q + "pb = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle " + cp.h + ", i32 " + cp.idx + ", i32 4, i8 7, i32 4)",
                "  " + Q + "qb = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle " + cp.h + ", i32 " + cp.idx + ", i32 16, i8 15, i32 4)"};
            for (int k = 0; k < 3; ++k) code.push_back("  " + Q + "pi" + I(k) + " = extractvalue %dx.types.ResRet.i32 " + Q + "pb, " + I(k));
            for (int k = 0; k < 4; ++k) code.push_back("  " + Q + "qi" + I(k) + " = extractvalue %dx.types.ResRet.i32 " + Q + "qb, " + I(k));
            Lines hb = hash_block(Q, {Q + "qi0", Q + "qi1", Q + "qi2", Q + "qi3"}, {Q + "pi0", Q + "pi1", Q + "pi2"});
            code.insert(code.end(), hb.begin(), hb.end());
            code.push_back("  " + Q + "px = extractvalue %dx.types.ResRet.f32 " + cp.v + ", 0");
            code.push_back("  " + Q + "py = extractvalue %dx.types.ResRet.f32 " + cp.v + ", 1");
            Lines wb = wind_block(Q, V, prec);
            code.insert(code.end(), wb.begin(), wb.end());
            Lines& a = after[cp.line];
            a.insert(a.end(), code.begin(), code.end());
        }
        const std::string Q = done_cp[cp.line];
        int lns[3];
        for (int k = 0; k < 3; ++k) lns[k] = ir.def(pp.tw[k]);
        const int at = *std::max_element(lns, lns + 3);
        if (at < cp.line) throw PatchError("position path before control point load");
        for (int i = *std::min_element(lns, lns + 3); i <= at; ++i)
            if (starts_with(lines[i], "; <label>") || word_start(lines[i])) throw PatchError("TW defs span blocks");
        for (int i = cp.line; i <= at; ++i)
            if (word_start(lines[i])) throw PatchError("control point load outside the function of the path");
        for (int k = 0; k < 3; ++k)
            for (int ui : ir.users_of(pp.tw[k]))
                if (ui <= at) throw PatchError("TW" + I(k) + " used before insertion point");
        const std::string P = "%wb" + std::to_string(n) + "_";
        const std::string t = Q + (reg == 78 ? "tc" : "tp");
        Lines code = bend_block(P, Q, t, pp.rot[2], Q + "px", Q + "py", prec);
        code.push_back("  " + P + "x = fadd float " + pp.tw[0] + ", " + P + "ox" + prec);
        code.push_back("  " + P + "y = fadd float " + pp.tw[1] + ", " + P + "oy" + prec);
        code.push_back("  " + P + "z = fadd float " + pp.tw[2] + ", " + P + "oz" + prec);
        Lines& a = after[at];
        a.insert(a.end(), code.begin(), code.end());
        replace.push_back({at, pp.tw[0], P + "x"});
        replace.push_back({at, pp.tw[1], P + "y"});
        replace.push_back({at, pp.tw[2], P + "z"});
    }
    Lines out = lines;
    for (const auto& r : replace)
        for (int ui : ir.users_of(r.old))
            if (ui > r.at) rewrite_code(out[ui], r.old, r.neu);
    Lines fin;
    fin.reserve(out.size() + 2000);
    for (int i = 0; i < static_cast<int>(out.size()); ++i) {
        fin.push_back(out[i]);
        auto it = after.find(i);
        if (it != after.end()) fin.insert(fin.end(), it->second.begin(), it->second.end());
    }
    std::string t2 = join_lines(fin);
    const std::string decl = "declare %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32, %dx.types.Handle, i32, i32, i8, i32)";
    auto attr_group = [&](const std::string& attr) -> std::string {
        // re.search(r'^attributes (#\d+) = \{ nounwind <attr> \}', t2, re.M)
        const std::string pat = "attributes #`D = { nounwind " + attr + " }";
        for (size_t p = 0; p < t2.size();) {
            caps.clear();
            if (rx_match(t2, p, pat, &caps)) return "#" + caps[0];
            size_t nl = t2.find('\n', p);
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
        return {};
    };
    if (!contains(t2, decl)) {
        std::string g = attr_group("readonly");
        if (g.empty()) throw PatchError("no readonly attribute group");
        if (!contains(t2, "%dx.types.ResRet.i32 = type"))
            t2 = replace_first(t2, "%dx.types.ResRet.f32 = type",
                               "%dx.types.ResRet.i32 = type { i32, i32, i32, i32, i32 }\n%dx.types.ResRet.f32 = type");
        t2 = replace_first(t2, "\nattributes ", "\n" + decl + " " + g + "\n\nattributes ");
    }
    if (!contains(t2, "declare float @dx.op.unary.f32(i32, float)")) {
        std::string g = attr_group("readnone");
        if (g.empty()) throw PatchError("no readnone attribute group");
        t2 = replace_first(t2, "\nattributes ", "\ndeclare float @dx.op.unary.f32(i32, float) " + g + "\n\nattributes ");
    }
    return {t2, "{'paths': " + std::to_string(plans.size()) + ", 'cp_loads': " + std::to_string(done_cp.size()) + "}"};
}
