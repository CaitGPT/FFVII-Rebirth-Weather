// WeatherFoliageBuilder: builds the Weather mod's optional Weather Foliage pak from the player's own game files.
//
// The pak replaces MassiveEnvironment shaders in the game's global shader archive (plant bend in the wind, wet
// ground and puddles). It contains the game's own shader bytecode, so it can never be published: every player builds
// it here. This is a port of the tested Python tool (build_foliage_test.py --mode bendwet); its output is
// byte-identical.
//
//   WeatherFoliageBuilder.exe [--game <folder>] [--out <file>] [--remove]
#include "dxc.hpp"
#include "pak.hpp"
#include "patchers.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace {

const char* const VERSION = "1.0.0";
const std::string ARCHIVE_PATH = "End/Content/ShaderArchive-Global-PCD3D_SM6.ushaderbytecode";
const std::string KNOWN_SHA256 = "a9bcc29051baf7dbf9f9f1d0a7bcad128edd701057a6e73160c920155e6d3f5b";  // 1.005, Epic and Steam
const wchar_t* const PAK_NAME = L"zz_WeatherFoliage_P.pak";
const char* const MS_TYPES[] = {"FMassiveEnvironmentInBasePassMS", "FMassiveEnvironmentInBasePassBatchedMS",
                                "FMassiveEnvironmentInPrePassMS", "FMassiveEnvironmentInPrePassBatchedMS"};
const char* const PS_TYPES[] = {"FMassiveEnvironmentInBasePassPS", "FMassiveEnvironmentInBasePassBatchedPS"};

std::ofstream g_log;

void say(const std::string& s) {
    std::cout << s << "\n";
    std::cout.flush();
    if (g_log) g_log << s << "\n";
}
void log_only(const std::string& s) {
    if (g_log) g_log << s << "\n";
}

std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path exe_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf);
        }
        buf.resize(buf.size() * 2);
    }
}

bool looks_like_game(const fs::path& p) {
    // Remake Intergrade has the same pak layout: the launcher's name tells them apart.
    std::error_code ec;
    return fs::is_regular_file(p / L"ff7rebirth.exe", ec) &&
           fs::is_regular_file(p / L"End" / L"Content" / L"Paks" / L"pakchunk0-WindowsNoEditor.pak", ec);
}

std::wstring reg_string(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buf[1024];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    return {};
}

std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Values of "key": "value" pairs in a VDF or JSON file, with \\ unescaped.
std::vector<std::wstring> quoted_values(const std::string& text, const std::string& key, bool json) {
    std::vector<std::wstring> out;
    const std::string k = "\"" + key + "\"";
    for (size_t p = text.find(k); p != std::string::npos; p = text.find(k, p + 1)) {
        size_t q = p + k.size();
        while (q < text.size() && (text[q] == ' ' || text[q] == '\t' || (json && text[q] == ':'))) ++q;
        if (q >= text.size() || text[q] != '"') continue;
        std::string v;
        for (++q; q < text.size() && text[q] != '"'; ++q) {
            if (text[q] == '\\' && q + 1 < text.size()) ++q;
            v += text[q];
        }
        int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), static_cast<int>(v.size()), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, v.data(), static_cast<int>(v.size()), w.data(), n);
        out.push_back(w);
    }
    return out;
}

std::vector<fs::path> find_games(const fs::path& exe_dir) {
    std::vector<fs::path> c;
    // 1. the exe sits inside the game folder
    for (fs::path p = exe_dir; !p.empty(); p = p.parent_path()) {
        if (looks_like_game(p)) return {p};
        if (p == p.root_path() || p.parent_path() == p) break;
    }
    // 2. Steam libraries
    std::vector<fs::path> steam;
    for (auto s : {reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                   reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
                   reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath")})
        if (!s.empty()) steam.emplace_back(s);
    for (const auto& s : steam) {
        c.push_back(s / L"steamapps" / L"common" / L"FINAL FANTASY VII REBIRTH");
        for (const auto& lib : quoted_values(read_text(s / L"steamapps" / L"libraryfolders.vdf"), "path", false))
            c.push_back(fs::path(lib) / L"steamapps" / L"common" / L"FINAL FANTASY VII REBIRTH");
    }
    // 3. Epic Games Launcher manifests
    wchar_t pd[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    fs::path manifests = (n && n < MAX_PATH ? fs::path(pd) : fs::path(L"C:\\ProgramData")) / L"Epic" /
                         L"EpicGamesLauncher" / L"Data" / L"Manifests";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(manifests, ec))
        if (e.path().extension() == L".item")
            for (const auto& loc : quoted_values(read_text(e.path()), "InstallLocation", true)) c.emplace_back(loc);
    // 4. the usual folders on every drive
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; ++d) {
        if (!(drives & (1u << d))) continue;
        std::wstring root = std::wstring(1, static_cast<wchar_t>(L'A' + d)) + L":\\";
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        for (const wchar_t* sub : {L"SteamLibrary\\steamapps\\common\\FINAL FANTASY VII REBIRTH",
                                   L"Program Files (x86)\\Steam\\steamapps\\common\\FINAL FANTASY VII REBIRTH",
                                   L"Steam\\steamapps\\common\\FINAL FANTASY VII REBIRTH",
                                   L"Epic Games\\FinalFantasyVIIRebirth",
                                   L"Program Files\\Epic Games\\FinalFantasyVIIRebirth"})
            c.push_back(fs::path(root) / sub);
    }
    std::vector<fs::path> found;
    std::set<std::wstring> seen;
    for (const auto& p : c) {
        if (!looks_like_game(p)) continue;
        std::wstring key = fs::weakly_canonical(p, ec).wstring();
        for (auto& ch : key) ch = static_cast<wchar_t>(towlower(ch));
        if (seen.insert(key).second) found.push_back(p);
    }
    return found;
}

bool stdin_is_console() {
    DWORD mode;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
}

bool started_by_double_click() {
    DWORD ids[4];
    return GetConsoleProcessList(ids, 4) == 1;
}

void lower_priority() {
    // Below normal, like the Python tool; never raise a lower class we were started with.
    DWORD cls = GetPriorityClass(GetCurrentProcess());
    if (cls != IDLE_PRIORITY_CLASS && cls != BELOW_NORMAL_PRIORITY_CLASS)
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
}

std::string now_text() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}

bool is_ascii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return false;
    return true;
}

std::string py_bytes(const std::string& fcc) { return "b'" + fcc + "'"; }

// Port of build_foliage_test.py patch_blob (mode bendwet).
Bytes patch_blob(const Bytes& blob, bool ground, std::string& info) {
    static const uint8_t tag[4] = {'D', 'X', 'B', 'C'};
    auto it = std::search(blob.begin(), blob.end(), tag, tag + 4);
    if (it == blob.end() || static_cast<size_t>(it - blob.begin()) + 28 > blob.size()) throw PatchError("no DXBC container");
    const size_t i = static_cast<size_t>(it - blob.begin());
    const size_t sz = rd<uint32_t>(&blob[i + 24]);
    const size_t end = std::min(blob.size(), i + sz);
    const Bytes dx(blob.begin() + i, blob.begin() + end);
    const std::string text = dxc_disassemble(dx);
    if (!is_ascii(text)) throw PatchError("disassembly is not plain ASCII");
    // Combined contract: no patched shader may read a View word that either helper writes.
    check_view_reads(parse(text), written_words());
    auto [t2, inf] = ground ? ground_wet_patch(text) : bend_patch(text);
    info = inf;
    DxcResult a = dxc_assemble(t2);
    if (a.status != 0 || a.data.empty()) throw PatchError("assemble: " + a.msg.substr(0, 500));
    std::map<std::string, Bytes> newp;
    for (auto& [fcc, data] : dxbc_parts(a.data)) newp[fcc] = data;
    std::vector<std::pair<std::string, Bytes>> out;
    for (auto& [fcc, data] : dxbc_parts(dx)) {
        if (fcc == "DXIL" || fcc == "STAT" || fcc == "HASH") {
            auto f = newp.find(fcc);
            if (f == newp.end()) throw PatchError(py_bytes(fcc));
            out.emplace_back(fcc, f->second);
        } else if ((fcc == "SFI0" || fcc == "ISG1" || fcc == "OSG1" || fcc == "PSV0") &&
                   (!newp.count(fcc) || newp[fcc] != data)) {
            throw PatchError("part " + py_bytes(fcc) + " changed");
        } else {
            out.emplace_back(fcc, data);
        }
    }
    DxcResult v = dxc_validate(dxbc_build(out), true);
    if (v.status != 0 || v.data.size() < 20 ||
        std::all_of(v.data.begin() + 4, v.data.begin() + 20, [](uint8_t b) { return b == 0; }))
        throw PatchError("validate: " + v.msg.substr(0, 500));
    Bytes r(blob.begin(), blob.begin() + i);
    append(r, v.data);
    r.insert(r.end(), blob.begin() + end, blob.end());
    return r;
}

void write_file_atomic(const fs::path& target, const Bytes& data) {
    fs::path tmp = target;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) throw Fatal("cannot write " + u8(tmp));
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        f.close();
        if (!f) {
            std::error_code ec;
            fs::remove(tmp, ec);
            throw Fatal("could not write " + u8(tmp) + " (disk full?)");
        }
    }
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD err = GetLastError();
        std::error_code ec;
        fs::remove(tmp, ec);
        throw Fatal("could not replace " + u8(target) + " (error " + std::to_string(err) +
                    "). If the game is running, close it and run the builder again.");
    }
}

struct Options {
    fs::path game, out;
    bool remove = false, help = false;
};

Options parse_args(int argc, wchar_t** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if ((a == L"--game" || a == L"--out") && i + 1 < argc) (a == L"--game" ? o.game : o.out) = argv[++i];
        else if (a == L"--remove") o.remove = true;
        else if (a == L"--help" || a == L"-h" || a == L"/?") o.help = true;
        else throw Fatal("unknown argument; use --help");
    }
    return o;
}

fs::path choose_game(const Options& o, const fs::path& exe_dir) {
    if (!o.game.empty()) {
        if (!looks_like_game(o.game))
            throw Fatal(u8(o.game) + " is not a FINAL FANTASY VII REBIRTH folder (it should hold ff7rebirth.exe and End\\Content\\Paks).");
        return o.game;
    }
    auto games = find_games(exe_dir);
    if (games.empty())
        throw Fatal("Could not find FINAL FANTASY VII REBIRTH. Put WeatherFoliageBuilder.exe in the game folder, "
                    "or run it with --game \"<game folder>\".");
    if (games.size() == 1) return games[0];
    say("Found more than one copy of the game:");
    for (size_t k = 0; k < games.size(); ++k) say("  " + std::to_string(k + 1) + ". " + u8(games[k]));
    if (!stdin_is_console()) throw Fatal("Choose one with --game \"<game folder>\".");
    for (;;) {
        std::cout << "Type the number of the copy to build for, then press Enter: ";
        std::string line;
        if (!std::getline(std::cin, line)) throw Fatal("No choice made.");
        try {
            size_t k = std::stoul(line);
            if (k >= 1 && k <= games.size()) return games[k - 1];
        } catch (const std::exception&) {
        }
    }
}

int run(int argc, wchar_t** argv) {
    const auto t0 = std::chrono::steady_clock::now();
    Options o = parse_args(argc, argv);
    if (o.help) {
        std::cout << "WeatherFoliageBuilder " << VERSION
                  << "\nBuilds the Weather mod's optional Weather Foliage pak from your own game files.\n\n"
                     "  WeatherFoliageBuilder.exe [--game <folder>] [--out <file>] [--remove]\n\n"
                     "  --game    the game folder (default: the folder this exe is in, else Steam/Epic)\n"
                     "  --out     write the pak here instead of <game>\\End\\Content\\Paks\\~mods\\zz_WeatherFoliage_P.pak\n"
                     "  --remove  delete the pak this tool made\n";
        return 0;
    }
    const fs::path exe = exe_path();
    const fs::path exe_dir = exe.parent_path();
    fs::path log_path = exe_dir / L"WeatherFoliageBuilder.log";
    g_log.open(log_path, std::ios::trunc);
    if (!g_log) {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        log_path = fs::path(tmp) / L"WeatherFoliageBuilder.log";
        g_log.open(log_path, std::ios::trunc);
    }
    lower_priority();
    say("Weather Foliage builder " + std::string(VERSION));
    log_only("# started " + now_text() + "  " + u8(exe));

    const fs::path game = choose_game(o, exe_dir);
    say("Game: " + u8(game));
    const fs::path target = o.out.empty() ? game / L"End" / L"Content" / L"Paks" / L"~mods" / PAK_NAME : fs::absolute(o.out);

    if (o.remove) {
        std::error_code ec;
        if (!fs::exists(target, ec)) {
            say("Nothing to remove: " + u8(target) + " does not exist.");
            return 0;
        }
        if (!pak_holds(target, ARCHIVE_PATH))
            throw Fatal(u8(target) + " is not a Weather Foliage pak; left it alone.");
        if (!fs::remove(target, ec)) throw Fatal("could not delete " + u8(target) + ": " + ec.message() +
                                                 ". If the game is running, close it and try again.");
        say("Removed " + u8(target) + ". The game's plants and ground are back to normal.");
        return 0;
    }

    DxcInfo dxc = dxc_load(exe_dir);
    log_only("# DirectX Shader Compiler: " + u8(dxc.folder) + "  dxcompiler " + dxc.compiler_version + ", dxil " +
             dxc.validator_version);

    say("Reading the game's shader archive...");
    const fs::path pakchunk = game / L"End" / L"Content" / L"Paks" / L"pakchunk0-WindowsNoEditor.pak";
    const Bytes data = find_in_pak(pakchunk, ARCHIVE_PATH);
    const std::string sha = hex(sha256(data));
    log_only("# archive " + ARCHIVE_PATH + "  " + std::to_string(data.size()) + " bytes  sha256 " + sha);
    if (sha != KNOWN_SHA256) {
        // An old pak would put 1.005's shaders over an updated game's: take ours away (only into ~mods, only a pak
        // that holds the shader archive, never with --out).
        std::string removed;
        std::error_code ec;
        if (o.out.empty() && fs::exists(target, ec) && pak_holds(target, ARCHIVE_PATH)) {
            removed = fs::remove(target, ec) ? " The Weather Foliage pak built for the earlier version was removed, so "
                                               "the game's own shaders are used."
                                             : " Delete " + u8(target) + " yourself (close the game first): it was "
                                               "built for the earlier version.";
        }
        throw Fatal("This game version's shader archive is not the one Weather Foliage was tested with (game "
                    "version 1.005). The game has probably been updated; no pak written." + removed +
                    " Look for a newer Weather release. (archive sha256 " + sha + ")");
    }

    const ShaderArchive arc = archive_read(data);
    std::map<size_t, Bytes> reps;
    std::map<std::pair<std::string, std::string>, int> summary;
    int fails = 0, wanted_total = 0, done = 0;
    say("Patching plant and ground shaders (this takes under a minute)...");
    for (size_t k = 0; k < arc.entries.size(); ++k) {
        const ShaderEntry& e = arc.entries[k];
        if (arc.base + e.offset + e.size > data.size()) throw Fatal("shader archive is damaged");
        const uint8_t* raw = data.data() + arc.base + e.offset;
        Bytes blob;
        try {
            blob = e.size != e.usize ? lz4dec(raw, e.size) : Bytes(raw, raw + e.size);
        } catch (const std::exception&) {
            throw Fatal("entry " + std::to_string(k) + " did not decompress");
        }
        if (blob.size() != e.usize) throw Fatal("entry " + std::to_string(k) + " did not decompress");
        static const std::string G = "Global/";
        std::string_view bv(reinterpret_cast<const char*>(blob.data()), blob.size());
        size_t j = bv.rfind(G);
        std::string name;
        if (j != std::string_view::npos) {
            size_t s = bv.find('/', j + 7);
            size_t stop = s == std::string_view::npos ? bv.size() - 1 : s;  // Python: blob[a:-1]
            if (stop > j + 7) name = std::string(bv.substr(j + 7, stop - (j + 7)));
        }
        const bool ms = std::any_of(std::begin(MS_TYPES), std::end(MS_TYPES), [&](const char* t) { return name == t; });
        const bool ps = std::any_of(std::begin(PS_TYPES), std::end(PS_TYPES), [&](const char* t) { return name == t; });
        if (!ms && !ps) continue;
        ++wanted_total;
        size_t colon = bv.find(':', j);
        std::string perm(bv.substr(j, (colon == std::string_view::npos ? bv.size() - 1 : colon) - j));
        try {
            std::string info;
            Bytes rep = patch_blob(blob, ps, info);
            log_only(std::to_string(k) + "\t" + name + "\tOK\t" + perm + "\t" + info + "\t" + hex(sha256(rep)));
            reps[k] = std::move(rep);
            ++summary[{name, "OK"}];
        } catch (const NotGround& ex) {
            log_only(std::to_string(k) + "\t" + name + "\tVANILLA\t" + perm + "\t" + ex.what());
            ++summary[{name, "VANILLA"}];
        } catch (const Fatal&) {
            throw;
        } catch (const std::exception& ex) {
            ++fails;
            log_only(std::to_string(k) + "\t" + name + "\tSKIPPED\t" + std::string(ex.what()).substr(0, 200));
            ++summary[{name, "SKIPPED"}];
        }
        ++done;
        if (done % 20 == 0) {
            std::cout << "\r  " << done << " shaders checked, " << reps.size() << " patched" << std::flush;
        }
    }
    std::cout << "\r  " << done << " shaders checked, " << reps.size() << " patched\n";
    log_only("shaders replaced " + std::to_string(reps.size()) + " skipped (left vanilla) " + std::to_string(fails));
    for (const auto& [key, n] : summary) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "  %-45s %-8s %d", key.first.c_str(), key.second.c_str(), n);
        log_only(buf);
    }
    if (fails || reps.empty()) {
        // Base pass, depth prepass and the pixel shaders must agree on every plant, or plants flicker; a partial
        // build is worse than none.
        throw Fatal(std::to_string(fails) + " shader(s) could not be patched (see the log); no pak written. "
                    "Your game was not changed.");
    }
    say("Writing the pak...");
    Bytes pak = pak_write(ARCHIVE_PATH, archive_build(data, reps));
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    write_file_atomic(target, pak);
    const std::string pak_sha = hex(sha256(pak));
    log_only("# wrote " + u8(target) + "  " + std::to_string(pak.size()) + " bytes  sha256 " + pak_sha);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    char tbuf[32];
    std::snprintf(tbuf, sizeof(tbuf), "%.0f", secs);
    say("");
    say("Done in " + std::string(tbuf) + " s. " + std::to_string(reps.size()) + " shaders patched; " +
        std::to_string(wanted_total - static_cast<int>(reps.size())) + " debug shaders left as they were.");
    say("Wrote " + u8(target) + " (" + std::to_string(pak.size() / (1024 * 1024)) + " MB).");
    say("Plants sway and the ground gets wet only while the Weather mod runs; without it this pak changes nothing.");
    say("To remove it, run WeatherFoliageBuilder.exe --remove, or delete that file.");
    const fs::path old_test = game / L"End" / L"Content" / L"Paks" / L"~mods" / L"zz_WeatherFoliageTest_P.pak";
    if (fs::exists(old_test, ec))
        say("Note: an older test pak is also installed (" + u8(old_test) + "). Delete it, so that only one Weather "
            "Foliage pak is loaded.");
    say("Log: " + u8(log_path));
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    const bool pause = started_by_double_click();
    int rc = 1;
    try {
        rc = run(argc, argv);
    } catch (const std::exception& ex) {
        say("");
        say(std::string("Stopped: ") + ex.what());
        rc = 1;
    }
    if (g_log) g_log << "# exit " << rc << "\n";
    g_log.close();
    if (pause) {
        std::cout << "\nPress Enter to close this window." << std::flush;
        std::string line;
        std::getline(std::cin, line);
    }
    return rc;
}
