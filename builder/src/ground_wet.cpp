// Port of ground_wet.py (build F: wet ground and puddles). The emitted text must match the Python tool byte for
// byte; see ground_wet.py for the formula and the contract with the helper.
#include "patchers.hpp"

#include <algorithm>
#include <set>

namespace {

constexpr uint32_t MAGIC = 0x54455721;
struct Slot {
    const char* name;
    int off;
};
const std::vector<Slot> SLOTS = {{"magic", 0x1288}, {"wet", 0x128C},   {"film", 0x11D8},
                                 {"darken", 0x11DC}, {"gloss", 0x0DC8}, {"floor", 0x0DCC},
                                 {"vertical", 0x0AAC}, {"foliage", 0x0CEC}, {"ssr", 0x0B2C}};
const std::vector<Slot> PUDDLE_SLOTS = {{"pcover", 0x04EC}, {"pfreq", 0x10DC}, {"psoft", 0x10EC},
                                        {"pdark", 0x10FC},  {"prefl", 0x044C}, {"ppow", 0x045C},
                                        {"ptr", 0x04BC},    {"ptg", 0x04CC},   {"ptb", 0x04DC}};
const std::vector<Slot> REFL_SLOTS(PUDDLE_SLOTS.begin() + 4, PUDDLE_SLOTS.end());
const std::vector<Slot> PUDDLE_SLOTS_ENTRY(PUDDLE_SLOTS.begin(), PUDDLE_SLOTS.begin() + 4);
const std::vector<Slot> SHEEN_SLOTS = {{"sheen", 0x046C}};
const int ROW_SVPOS[4] = {52, 53, 54, 55};
constexpr int ROW_PVT = 78;
constexpr int ROW_CAM = 76;
constexpr double WATER_F0 = 0.02;
const int WIND_WORDS[] = {0xA54, 0xA58, 0xA5C, 0xB04, 0xB08, 0xB0C, 0xBE4, 0xBE8, 0xBEC, 0xF94, 0xF98, 0xF9C,
                          0x1244, 0x1248, 0x124C, 0xC28, 0xC2C, 0xF68, 0xF6C, 0x1038, 0x103C, 0x1268, 0x126C};
const char* const SHADING_MODEL_1 = "0x3F70101020000000";
constexpr double PUDDLE_ROUGHNESS = 0.02;
const double OCT2[5] = {0.8, 0.6, 2.17, 17.3, 9.1};
const uint32_t HASH[3] = {0x8DA6B343, 0xD8163841, 0xCB1AB31F};
constexpr double CLAMP_P = 1.0e6;

std::string I(long long v) { return std::to_string(v); }

struct Em {
    Lines c;
    std::string op(const std::string& d, const std::string& rhs) {
        c.push_back("  %gw_" + d + " = " + rhs);
        return "%gw_" + d;
    }
    std::string f(const std::string& d, const std::string& o, const std::string& a, const std::string& b) {
        return op(d, o + " float " + a + ", " + b);
    }
    std::string un(const std::string& d, int code, const std::string& a) {
        return op(d, "call float @dx.op.unary.f32(i32 " + I(code) + ", float " + a + ")");
    }
    std::string bi(const std::string& d, int code, const std::string& a, const std::string& b) {
        return op(d, "call float @dx.op.binary.f32(i32 " + I(code) + ", float " + a + ", float " + b + ")");
    }
    std::string sat(const std::string& d, const std::string& a) { return un(d, 7, a); }
    std::string i(const std::string& d, const std::string& o, const std::string& a, const std::string& b) {
        return op(d, o + " i32 " + a + ", " + b);
    }
    std::string cb(const std::string& d, const std::string& V, int reg) {
        return op(d, "call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle " + V + ", i32 " + I(reg) + ")");
    }
    std::string ev(const std::string& d, const std::string& src, int k) {
        return op(d, "extractvalue %dx.types.CBufRet.f32 " + src + ", " + I(k));
    }
    std::string sel(const std::string& d, const std::string& cnd, const std::string& a, const std::string& b,
                    const std::string& t = "float") {
        return op(d, "select i1 " + cnd + ", " + t + " " + a + ", " + t + " " + b);
    }
    void raw(std::initializer_list<std::string> ls) { c.insert(c.end(), ls.begin(), ls.end()); }
};

std::string emit_noise(Em& E, const std::string& q, const std::string& x, const std::string& y) {
    std::string fx = E.un(q + "fx", 27, x), fy = E.un(q + "fy", 27, y);
    std::string tx = E.f(q + "tx", "fsub", x, fx), ty = E.f(q + "ty", "fsub", y, fy);
    std::string u[2];
    const std::pair<std::string, std::string> ts[2] = {{"x", tx}, {"y", ty}};
    for (int k = 0; k < 2; ++k) {
        const auto& [a, t] = ts[k];
        std::string t2 = E.f(q + "q2" + a, "fmul", t, t);
        std::string t3 = E.f(q + "q3" + a, "fmul", t, fc(2.0));
        std::string t4 = E.f(q + "q4" + a, "fsub", fc(3.0), t3);
        u[k] = E.f(q + "u" + a, "fmul", t2, t4);
    }
    std::string ix = E.op(q + "ix", "fptosi float " + fx + " to i32");
    std::string iy = E.op(q + "iy", "fptosi float " + fy + " to i32");
    std::string ax0 = E.i(q + "ax0", "mul", ix, i32c(HASH[0])), ax1 = E.i(q + "ax1", "add", ax0, i32c(HASH[0]));
    std::string ay0 = E.i(q + "ay0", "mul", iy, i32c(HASH[1])), ay1 = E.i(q + "ay1", "add", ay0, i32c(HASH[1]));
    std::string h[2][2];
    const std::string axs[2] = {ax0, ax1}, ays[2] = {ay0, ay1};
    for (int cx = 0; cx < 2; ++cx)
        for (int cy = 0; cy < 2; ++cy) {
            const std::string k = q + I(cx) + I(cy);
            std::string a0 = E.i(k + "a", "xor", axs[cx], ays[cy]);
            std::string a1 = E.i(k + "b", "mul", a0, i32c(HASH[2]));
            std::string a2 = E.i(k + "c", "lshr", a1, "15");
            std::string a3 = E.i(k + "d", "xor", a1, a2);
            std::string a4 = E.i(k + "e", "and", a3, "16777215");
            std::string a5 = E.op(k + "f", "uitofp i32 " + a4 + " to float");
            h[cx][cy] = E.f(k + "g", "fmul", a5, fc(1.0 / 16777216.0));
        }
    std::string rows[2];
    for (int cy = 0; cy < 2; ++cy) {
        std::string d = E.f(q + "l" + I(cy), "fsub", h[1][cy], h[0][cy]);
        std::string e = E.f(q + "m" + I(cy), "fmul", d, u[0]);
        rows[cy] = E.f(q + "r" + I(cy), "fadd", h[0][cy], e);
    }
    std::string d = E.f(q + "ld", "fsub", rows[1], rows[0]);
    std::string e = E.f(q + "le", "fmul", d, u[1]);
    return E.f(q + "v", "fadd", rows[0], e);
}

using Ins = std::map<std::string, std::string>;

Lines wet_block(const std::string& V, bool masked, const Ins& ins, const std::string& pred) {
    Em E;
    const std::string Q = "%gw_";
    auto in = [&](const char* k) { return ins.at(k); };
    std::vector<Slot> slots = SLOTS;
    if (!masked) {
        slots.insert(slots.end(), PUDDLE_SLOTS_ENTRY.begin(), PUDDLE_SLOTS_ENTRY.end());
        slots.insert(slots.end(), SHEEN_SLOTS.begin(), SHEEN_SLOTS.end());
    }
    std::set<int> regs;
    for (const auto& s : slots) regs.insert(s.off / 16);
    for (int r : regs) E.cb("c" + I(r), V, r);
    for (const auto& s : slots) E.ev(std::string(s.name) + "0", "%gw_c" + I(s.off / 16), (s.off % 16) / 4);
    E.op("mgi", "bitcast float %gw_magic0 to i32");
    E.op("en", "icmp eq i32 %gw_mgi, " + I(MAGIC));
    for (size_t k = 1; k < SLOTS.size(); ++k) E.sat(SLOTS[k].name, Q + SLOTS[k].name + "0");
    E.raw({
        "  " + Q + "n0 = fmul float " + in("n1z") + ", 2.000000e+00",
        "  " + Q + "n = fadd float " + Q + "n0, -1.000000e+00",
        "  " + Q + "iv = fsub float 1.000000e+00, " + Q + "vertical",
        "  " + Q + "e0 = fmul float " + Q + "iv, " + Q + "n",
        "  " + Q + "e1 = fadd float " + Q + "e0, " + Q + "vertical",
        "  " + Q + "e = call float @dx.op.unary.f32(i32 7, float " + Q + "e1)",
        "  " + Q + "ef = fmul float " + Q + "e, " + (masked ? Q + "foliage" : std::string("1.000000e+00")),
        "  " + Q + "wd = fmul float " + Q + "wet, " + Q + "ef",
        "  " + Q + "ao = call float @dx.op.unary.f32(i32 7, float " + in("ao") + ")",
        "  " + Q + "cv0 = fsub float 1.000000e+00, " + Q + "ao",
        "  " + Q + "cv1 = fmul float " + Q + "cv0, 5.000000e-01",
        "  " + Q + "cv = fadd float " + Q + "cv1, 1.000000e+00",
        "  " + Q + "wf0 = fmul float " + Q + "film, " + Q + "ef",
        "  " + Q + "wf1 = fmul float " + Q + "wf0, " + Q + "cv",
        "  " + Q + "wf = call float @dx.op.unary.f32(i32 7, float " + Q + "wf1)",
        "  " + Q + "m = call float @dx.op.unary.f32(i32 7, float " + in("m") + ")",
        "  " + Q + "im = fsub float 1.000000e+00, " + Q + "m",
        "  " + Q + "p0 = fmul float " + in("r") + ", 2.000000e+00",
        "  " + Q + "p1 = fadd float " + Q + "p0, -5.000000e-01",
        "  " + Q + "p2 = call float @dx.op.unary.f32(i32 7, float " + Q + "p1)",
        "  " + Q + "p = fmul float " + Q + "p2, " + Q + "im",
        "  " + Q + "q0 = fmul float " + Q + "p, " + fc(0.7),
        "  " + Q + "q = fadd float " + Q + "q0, " + fc(0.3),
        "  " + Q + "d0 = fmul float " + Q + "wd, " + Q + "darken",
        "  " + Q + "d1 = fmul float " + Q + "d0, " + Q + "im",
        "  " + Q + "d2 = fmul float " + Q + "d1, " + Q + "q",
        "  " + Q + "k = fsub float 1.000000e+00, " + Q + "d2",
    });
    for (int i = 0; i < 3; ++i) E.c.push_back("  " + Q + "k" + I(i) + " = fmul float " + ins.at("c" + I(i)) + ", " + Q + "k");
    E.raw({
        "  " + Q + "t0 = fmul float " + Q + "gloss, " + in("r"),
        "  " + Q + "t1 = fadd float " + Q + "t0, " + Q + "floor",
        "  " + Q + "t = call float @dx.op.binary.f32(i32 36, float " + Q + "t1, float " + in("r") + ")",
        "  " + Q + "u0 = fsub float " + Q + "t, " + in("r"),
        "  " + Q + "u1 = fmul float " + Q + "u0, " + Q + "wf",
        "  " + Q + "u = fadd float " + Q + "u1, " + in("r"),
        "  " + Q + "s0 = fmul float " + Q + "wf, " + Q + "ssr",
        "  " + Q + "s1 = call float @dx.op.unary.f32(i32 7, float " + Q + "s0)",
        "  " + Q + "s2 = fmul float " + Q + "s1, 1.500000e+01",
        "  " + Q + "s3 = call float @dx.op.unary.f32(i32 26, float " + Q + "s2)",
        "  " + Q + "s4 = fmul float " + Q + "s3, " + fc(16.0 / 255.0),
    });
    std::string col[3] = {Q + "k0", Q + "k1", Q + "k2"};
    std::string rough = Q + "u";
    if (!masked) {
        E.f("pt0", "fcmp ogt", Q + "pcover0", fc(0.0));
        E.f("pf0", "fcmp ogt", Q + "pfreq0", fc(0.0));
        E.f("fl0", "fcmp ogt", Q + "n", fc(0.9));
        E.f("sh0", "fcmp ogt", Q + "sheen0", fc(0.0));
        E.op("pu", "and i1 %gw_pt0, %gw_pf0");
        E.op("any", "or i1 %gw_pu, %gw_sh0");
        E.op("go0", "and i1 %gw_en, %gw_any");
        E.op("go", "and i1 %gw_go0, %gw_fl0");
        E.raw({"  br i1 %gw_go, label %gw_pud, label %gw_join", "", "gw_pud:"});
        E.op("sx", "call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 0, i32 undef)");
        E.op("sy", "call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 1, i32 undef)");
        E.op("sz", "call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 2, i32 undef)");
        for (int r : ROW_SVPOS) E.cb("c" + I(r), V, r);
        std::map<std::string, std::string> h;
        const char* comps4[4] = {"x", "y", "z", "w"};
        for (int k = 0; k < 4; ++k) {
            const std::string comp = comps4[k];
            std::string m0 = E.ev("m52" + comp, "%gw_c52", k), m1 = E.ev("m53" + comp, "%gw_c53", k);
            std::string m2 = E.ev("m54" + comp, "%gw_c54", k), m3 = E.ev("m55" + comp, "%gw_c55", k);
            std::string a = E.f("h0" + comp, "fmul", Q + "sx", m0);
            std::string b = E.f("h1" + comp, "fmul", Q + "sy", m1);
            std::string s = E.f("h2" + comp, "fadd", a, b);
            std::string z = E.f("h3" + comp, "fmul", Q + "sz", m2);
            std::string s2 = E.f("h4" + comp, "fadd", s, z);
            h[comp] = E.f("h" + comp, "fadd", s2, m3);
        }
        std::string iw = E.f("iw", "fdiv", fc(1.0), h["w"]);
        std::map<std::string, std::string> pv;
        pv["x"] = E.ev("pvx", "%gw_c" + I(ROW_PVT), 0);
        pv["y"] = E.ev("pvy", "%gw_c" + I(ROW_PVT), 1);
        std::string fq = E.bi("fq0", 35, Q + "pfreq0", fc(0.0));
        fq = E.bi("fq", 36, fq, fc(0.1));
        std::string sf = E.bi("sf0", 35, Q + "psoft0", fc(0.0));
        sf = E.bi("sf", 36, sf, fc(1000.0));
        std::map<std::string, std::string> P;
        for (const std::string comp : {"x", "y"}) {
            std::string t = E.f("tw" + comp, "fmul", h[comp], iw);
            std::string w = E.f("wo" + comp, "fsub", t, pv[comp]);
            std::string p = E.f("pp" + comp, "fmul", w, fq);
            p = E.bi("pq" + comp, 36, p, fc(CLAMP_P));
            P[comp] = E.bi("pc" + comp, 35, p, fc(-CLAMP_P));
        }
        std::string va = emit_noise(E, "na", P["x"], P["y"]);
        const double cs = OCT2[0], sn = OCT2[1], sc = OCT2[2], ox = OCT2[3], oy = OCT2[4];
        std::string a0 = E.f("r0", "fmul", P["x"], fc(cs)), a1 = E.f("r1", "fmul", P["y"], fc(sn));
        std::string qx = E.f("r2", "fsub", a0, a1);
        std::string b0 = E.f("r3", "fmul", P["x"], fc(sn)), b1 = E.f("r4", "fmul", P["y"], fc(cs));
        std::string qy = E.f("r5", "fadd", b0, b1);
        qx = E.f("r6", "fmul", qx, fc(sc));
        qx = E.f("r7", "fadd", qx, fc(ox));
        qy = E.f("r8", "fmul", qy, fc(sc));
        qy = E.f("r9", "fadd", qy, fc(oy));
        std::string vb = emit_noise(E, "nb", qx, qy);
        vb = E.f("vb", "fmul", vb, fc(0.5));
        std::string v = E.f("vs", "fadd", va, vb);
        v = E.f("v", "fmul", v, fc(1.0 / 1.5));
        std::string pt = E.sat("pcover", Q + "pcover0");
        pt = E.f("pthr", "fsub", fc(1.0), pt);
        std::string pm = E.f("pm0", "fsub", v, pt);
        pm = E.f("pm1", "fmul", pm, sf);
        pm = E.sat("pm2", pm);
        std::string g = E.f("g0", "fmul", Q + "n", fc(10.0));
        g = E.f("g1", "fadd", g, fc(-9.0));
        g = E.sat("g", g);
        pm = E.f("pm3", "fmul", pm, g);
        pm = E.sel("pm", Q + "pu", pm, fc(0.0));
        std::string pd = E.sat("pdark", Q + "pdark0");
        std::string pk = E.f("pk0", "fmul", pm, pd);
        pk = E.f("pk", "fsub", fc(1.0), pk);
        std::string pcol[3];
        for (int i = 0; i < 3; ++i) pcol[i] = E.f("pcol" + I(i), "fmul", Q + "k" + I(i), pk);
        std::set<int> rr = {ROW_CAM};
        for (const auto& s : REFL_SLOTS) rr.insert(s.off / 16);
        for (int r : rr) E.cb("c" + I(r), V, r);
        for (const auto& s : REFL_SLOTS) E.ev(std::string(s.name) + "0", "%gw_c" + I(s.off / 16), (s.off % 16) / 4);
        std::string dv[3];
        const char* comps3[3] = {"x", "y", "z"};
        for (int k = 0; k < 3; ++k) {
            const std::string comp = comps3[k];
            std::string t = comp == "z" ? E.f("tw" + comp, "fmul", h[comp], iw) : Q + "tw" + comp;
            std::string cam = E.ev("cm" + comp, "%gw_c" + I(ROW_CAM), k);
            std::string d = E.f("vd0" + comp, "fsub", t, cam);
            d = E.bi("vd1" + comp, 36, d, fc(CLAMP_P));
            dv[k] = E.bi("vd" + comp, 35, d, fc(-CLAMP_P));
        }
        std::string s0 = E.f("vl0", "fmul", dv[0], dv[0]), s1 = E.f("vl1", "fmul", dv[1], dv[1]);
        s0 = E.f("vl2", "fadd", s0, s1);
        s1 = E.f("vl3", "fmul", dv[2], dv[2]);
        s0 = E.f("vl4", "fadd", s0, s1);
        s0 = E.f("vl", "fadd", s0, fc(1.0e-4));
        std::string ri = E.un("vr", 25, s0);
        std::string az = E.un("vaz", 6, dv[2]);
        std::string cz = E.f("vc0", "fmul", az, ri);
        cz = E.sat("vc", cz);
        std::string x = E.f("fx0", "fsub", fc(1.0), cz);
        std::string pw = E.bi("fp0", 35, Q + "ppow0", fc(0.5));
        pw = E.bi("fp", 36, pw, fc(16.0));
        std::string lg = E.un("fl", 23, x);
        lg = E.f("fe0", "fmul", lg, pw);
        std::string ex = E.un("fe", 21, lg);
        std::string fr = E.f("fr0", "fmul", ex, fc(1.0 - WATER_F0));
        fr = E.f("fr", "fadd", fr, fc(WATER_F0));
        std::string a = E.sat("prefl", Q + "prefl0");
        a = E.f("ra0", "fmul", a, fr);
        a = E.f("ra", "fmul", a, pm);
        std::string sh = E.sat("sheen", Q + "sheen0");
        sh = E.f("sw0", "fmul", sh, fr);
        sh = E.f("sw1", "fmul", sh, Q + "wf");
        sh = E.f("sw2", "fmul", sh, g);
        std::string sip = E.f("sipm", "fsub", fc(1.0), pm);
        sh = E.f("sw", "fmul", sh, sip);
        a = E.f("ra2", "fadd", a, sh);
        std::string rcol[3];
        const char* tints[3] = {"ptr", "ptg", "ptb"};
        for (int i = 0; i < 3; ++i) {
            std::string t = E.sat(tints[i], Q + tints[i] + "0");
            std::string d = E.f("rd" + I(i), "fsub", t, pcol[i]);
            d = E.f("re" + I(i), "fmul", d, a);
            rcol[i] = E.f("rc" + I(i), "fadd", pcol[i], d);
        }
        for (int i = 0; i < 3; ++i) pcol[i] = rcol[i];
        std::string rt = E.bi("pr0", 36, fc(PUDDLE_ROUGHNESS), Q + "u");
        std::string rd = E.f("pr1", "fsub", rt, Q + "u");
        rd = E.f("pr2", "fmul", rd, pm);
        std::string prough = E.f("pr", "fadd", Q + "u", rd);
        std::string d0 = E.f("dx0", "fmul", in("n1x"), fc(2.0));
        d0 = E.f("dx", "fadd", d0, fc(-1.0));
        std::string d1 = E.f("dy0", "fmul", in("n1y"), fc(2.0));
        d1 = E.f("dy", "fadd", d1, fc(-1.0));
        std::string ip = E.f("ipm", "fsub", fc(1.0), pm);
        std::string l0 = E.f("lx", "fmul", d0, ip), l1 = E.f("ly", "fmul", d1, ip);
        std::string l2 = E.f("lz0", "fsub", fc(1.0), Q + "n");
        l2 = E.f("lz1", "fmul", l2, pm);
        l2 = E.f("lz", "fadd", Q + "n", l2);
        std::string s = E.f("ls0", "fmul", l0, l0);
        s1 = E.f("ls1", "fmul", l1, l1);
        s = E.f("ls2", "fadd", s, s1);
        s1 = E.f("ls3", "fmul", l2, l2);
        s = E.f("ls", "fadd", s, s1);
        std::string rs = E.un("rs", 25, s);
        std::string enc[3];
        const std::string ls[3] = {l0, l1, l2};
        for (int k = 0; k < 3; ++k) {
            const std::string comp = comps3[k];
            std::string t = E.f("nn" + comp, "fmul", ls[k], rs);
            t = E.f("ne0" + comp, "fmul", t, fc(0.5));
            t = E.f("ne1" + comp, "fadd", t, fc(0.5));
            enc[k] = E.sat("ne" + comp, t);
        }
        E.f("pz", "fcmp ogt", pm, fc(0.0));
        E.raw({"  br label %gw_join", "", "gw_join:"});
        for (int i = 0; i < 3; ++i)
            E.op("jc" + I(i), "phi float [ " + pcol[i] + ", %gw_pud ], [ %gw_k" + I(i) + ", " + pred + " ]");
        E.op("jr", "phi float [ " + prough + ", %gw_pud ], [ %gw_u, " + pred + " ]");
        E.op("jn", "phi i1 [ %gw_pz, %gw_pud ], [ false, " + pred + " ]");
        for (int k = 0; k < 3; ++k)
            E.op(std::string("je") + comps3[k], "phi float [ " + enc[k] + ", %gw_pud ], [ 0.000000e+00, " + pred + " ]");
        col[0] = Q + "jc0";
        col[1] = Q + "jc1";
        col[2] = Q + "jc2";
        rough = Q + "jr";
        const std::string src1[3] = {in("n1x"), in("n1y"), in("n1z")}, src5[3] = {in("n5x"), in("n5y"), in("n5z")};
        for (int k = 0; k < 3; ++k) {
            const std::string comp = comps3[k];
            E.op("jm" + comp, "select i1 %gw_jn, float %gw_je" + comp + ", float " + src1[k]);
            E.op("on1" + comp, "select i1 %gw_en, float %gw_jm" + comp + ", float " + src1[k]);
            E.op("jf" + comp, "select i1 %gw_jn, float %gw_je" + comp + ", float " + src5[k]);
            E.op("on5" + comp, "select i1 %gw_en, float %gw_jf" + comp + ", float " + src5[k]);
        }
    }
    for (int i = 0; i < 3; ++i) E.sel("o" + I(i), Q + "en", col[i], ins.at("c" + I(i)));
    E.sel("or", Q + "en", rough, in("r"));
    E.sel("ow", Q + "en", Q + "s4", in("w5"));
    return E.c;
}

bool word_start(const std::string& l) { return !l.empty() && is_word(l[0]); }

// re.fullmatch(r'-?[0-9.]+e[+-][0-9]+|0x[0-9A-F]{16}', v)
bool const_operand(const std::string& v) {
    if (v.size() == 18 && v[0] == '0' && v[1] == 'x' &&
        std::all_of(v.begin() + 2, v.end(), [](char c) { return is_digit(c) || (c >= 'A' && c <= 'F'); }))
        return true;
    size_t i = 0;
    if (i < v.size() && v[i] == '-') ++i;
    size_t s = i;
    while (i < v.size() && (is_digit(v[i]) || v[i] == '.')) ++i;
    if (i == s || i >= v.size() || v[i] != 'e') return false;
    ++i;
    if (i >= v.size() || (v[i] != '+' && v[i] != '-')) return false;
    ++i;
    s = i;
    while (i < v.size() && is_digit(v[i])) ++i;
    return i > s && i == v.size();
}

}  // namespace

std::vector<int> written_words() {
    std::vector<int> w;
    for (const auto* t : {&SLOTS, &PUDDLE_SLOTS, &SHEEN_SLOTS})
        for (const auto& s : *t) w.push_back(s.off);
    w.insert(w.end(), std::begin(WIND_WORDS), std::end(WIND_WORDS));
    return w;
}

std::pair<std::string, std::string> ground_wet_patch(const std::string& text) {
    IR ir = parse(text);
    const Lines& lines = ir.lines;
    const std::string V = view_handle(lines);
    if (V.empty()) throw PatchError("no View cbuffer");
    const int reads = check_view_reads(ir, written_words(), V);
    if (!rx_search(text, "@dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle `N, i32 `N, i32 0, i8 1, i32 4)"))
        throw NotGround("no colour texture (debug colour permutation)");
    std::map<std::pair<int, int>, std::pair<int, std::string>> stores;
    std::vector<std::string> caps;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        caps.clear();
        if (!rx_match(lines[i], 0, "`scall void @dx.op.storeOutput.f32(i32 5, i32 `D, i32 0, i8 `d, float `p)", &caps)) continue;
        if (caps[0].size() > 9) throw PatchError("output index out of range");
        std::pair<int, int> key = {std::stoi(caps[0]), caps[1][0] - '0'};
        if (stores.count(key))
            throw PatchError("output " + I(key.first) + "." + I(key.second) + " stored more than once");
        stores[key] = {i, py_strip(caps[2])};
    }
    const bool masked = contains(text, "@dx.op.discard");
    std::vector<std::pair<int, int>> need = {{1, 2}, {2, 0}, {2, 2}, {2, 3}, {3, 0}, {3, 1}, {3, 2}, {3, 3}, {5, 3}};
    if (!masked) need.insert(need.end(), {{1, 0}, {1, 1}, {5, 0}, {5, 1}, {5, 2}});
    for (auto k : need)
        if (!stores.count(k)) throw PatchError("no store for output " + I(k.first) + "." + I(k.second));
    if (stores[{2, 3}].second != SHADING_MODEL_1)
        throw PatchError("shading model is not the constant default lit: " + stores[{2, 3}].second);
    if (stores[{5, 3}].second != "0.000000e+00")
        throw PatchError("GBufferE.w is not the constant 0: " + stores[{5, 3}].second);
    // insertion order matters for the operand check below (Python dict order)
    std::vector<std::pair<std::string, std::string>> ins_order = {
        {"n1z", stores[{1, 2}].second}, {"m", stores[{2, 0}].second},  {"r", stores[{2, 2}].second},
        {"c0", stores[{3, 0}].second},  {"c1", stores[{3, 1}].second}, {"c2", stores[{3, 2}].second},
        {"ao", stores[{3, 3}].second},  {"w5", stores[{5, 3}].second}};
    std::vector<std::pair<std::pair<int, int>, std::string>> replace = {
        {{3, 0}, "%gw_o0"}, {{3, 1}, "%gw_o1"}, {{3, 2}, "%gw_o2"}, {{2, 2}, "%gw_or"}, {{5, 3}, "%gw_ow"}};
    if (!masked) {
        ins_order.insert(ins_order.end(), {{"n1x", stores[{1, 0}].second},
                                           {"n1y", stores[{1, 1}].second},
                                           {"n5x", stores[{5, 0}].second},
                                           {"n5y", stores[{5, 1}].second},
                                           {"n5z", stores[{5, 2}].second}});
        replace.insert(replace.end(), {{{1, 0}, "%gw_on1x"}, {{1, 1}, "%gw_on1y"}, {{1, 2}, "%gw_on1z"},
                                       {{5, 0}, "%gw_on5x"}, {{5, 1}, "%gw_on5y"}, {{5, 2}, "%gw_on5z"}});
    }
    Ins ins(ins_order.begin(), ins_order.end());
    int S = INT32_MAX, last = -1;
    for (const auto& [k, _] : replace) {
        S = std::min(S, stores[k].first);
        last = std::max(last, stores[k].first);
    }
    for (int i = S; i <= last; ++i)
        if (starts_with(lines[i], "; <label>") || word_start(lines[i])) throw PatchError("G-buffer stores span blocks");
    for (const auto& [_, v] : ins_order) {
        if (starts_with(v, "%")) {
            if (!ir.has_def(v)) throw PatchError("input " + v + " has no definition");
            if (ir.def(v) >= S) throw PatchError("input " + v + " defined after the first store");
        } else if (!const_operand(v)) {
            throw PatchError("unexpected operand " + v);
        }
    }
    std::string pred;
    if (!masked) {
        // The puddle branch splits the stores' block: it must end in `ret void` and the phi nodes need its name.
        size_t j = static_cast<size_t>(last) + 1;
        while (j < lines.size()) {
            const std::string st = py_strip(lines[j]);
            if (starts_with(st, "ret ") || starts_with(st, "br ") || starts_with(st, "switch ")) break;
            if (starts_with(lines[j], "; <label>") || word_start(lines[j])) throw PatchError("stores block has no terminator");
            ++j;
        }
        if (j >= lines.size() || py_strip(lines[j]) != "ret void") throw PatchError("stores block does not end in ret void");
        for (int i = S - 1; i >= 0; --i) {
            caps.clear();
            if (rx_match(lines[i], 0, "; <label>:`D", &caps)) {
                pred = "%" + caps[0];
                break;
            }
            if (rx_match(lines[i], 0, "define void @`w() {`$")) {
                if (i + 1 >= static_cast<int>(lines.size()) || !starts_with(lines[i + 1], "  %1 = "))
                    throw PatchError("entry block is not %0");
                pred = "%0";
                break;
            }
            if (word_start(lines[i])) throw PatchError("unexpected named block above the stores");
        }
        if (pred.empty()) throw PatchError("no block above the stores");
    }
    Lines out = lines;
    for (const auto& [k, neu] : replace) {
        const auto& [i, old] = stores[k];
        out[i] = replace_first(out[i], ", float " + old + ")", ", float " + neu + ")");
        if (!contains(out[i], neu)) throw PatchError("store " + I(k.first) + "." + I(k.second) + " not rewritten");
    }
    Lines wb = wet_block(V, masked, ins, pred);
    out.insert(out.begin() + S, wb.begin(), wb.end());
    std::string t2 = join_lines(out);
    const std::pair<const char*, const char*> decls[4] = {
        {"declare float @dx.op.unary.f32(i32, float)", "readnone"},
        {"declare float @dx.op.binary.f32(i32, float, float)", "readnone"},
        {"declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32)", "readnone"},
        {"declare %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32, %dx.types.Handle, i32)", "readonly"}};
    for (const auto& [decl, attr] : decls) {
        if (contains(t2, decl)) continue;
        std::string g;
        const std::string pat = std::string("attributes #`D = { nounwind ") + attr + " }";
        for (size_t p = 0; p < t2.size();) {
            caps.clear();
            if (rx_match(t2, p, pat, &caps)) {
                g = "#" + caps[0];
                break;
            }
            size_t nl = t2.find('\n', p);
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
        if (g.empty()) throw PatchError(std::string("no ") + attr + " attribute group");
        if (contains(decl, "CBufRet.f32") && !contains(t2, "%dx.types.CBufRet.f32 = type"))
            t2 = replace_first(t2, "%dx.types.Handle = type { i8* }",
                               "%dx.types.Handle = type { i8* }\n%dx.types.CBufRet.f32 = type { float, float, float, float }");
        t2 = replace_first(t2, "\nattributes ", "\n" + std::string(decl) + " " + g + "\n\nattributes ");
    }
    return {t2, "{'masked': " + I(masked) + ", 'view_reads': " + I(reads) + ", 'puddles': " + I(!masked) + "}"};
}
