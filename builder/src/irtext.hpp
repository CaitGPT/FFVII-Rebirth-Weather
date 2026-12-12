// Weather Foliage builder: the DXIL disassembly as text lines (port of irparse.py and the regular expressions the
// Python patchers use). The patched text must be byte-identical to the Python output, so every helper keeps the
// Python semantics (str.split, str.strip, re.match/re.search on ASCII text).
#pragma once
#include "common.hpp"

#include <map>
#include <string_view>
#include <unordered_map>

using Lines = std::vector<std::string>;

struct IR {
    Lines lines;
    std::unordered_map<std::string, int> defs;               // SSA name -> defining line
    std::unordered_map<std::string, std::vector<int>> users;  // SSA name -> lines using it (one entry per use)
    const std::vector<int>& users_of(const std::string& v) const;
    bool has_def(const std::string& v) const { return defs.count(v) != 0; }
    int def(const std::string& v) const;  // throws PatchError (Python KeyError) when missing
};

IR parse(const std::string& text);

// Python string helpers
bool py_space(char c);
std::string py_strip(std::string_view s);
std::string py_lstrip(std::string_view s);
inline bool is_word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
inline bool is_digit(char c) { return c >= '0' && c <= '9'; }
inline bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
inline bool contains(std::string_view s, std::string_view p) { return s.find(p) != std::string_view::npos; }
Lines split_lines(const std::string& text);
std::string join_lines(const Lines& lines);
std::string replace_first(const std::string& s, const std::string& old, const std::string& neu);
// The code part of a line (before the first ';'), or the whole line if it is a comment line.
std::string code_of(const std::string& line);

// A tiny regular-expression subset, enough for the patterns the Python patchers use. Literal text, plus:
//   `s  \s+          `n  (%[\w.]+)          `N  %[\w.]+ (no capture)
//   `D  (\d+)        `d  (\d)               `o  (%[\w.]+|[-\w.+]+)
//   `t  (?:f32|i32)  `f  (?:fast )?         `p  ([^)]+)
//   `w  \w+          `$  end of the string
// Every class here is followed in the patterns by a character it cannot match, so greedy matching without
// backtracking gives the same result as Python's re.
bool rx_match(std::string_view s, size_t pos, std::string_view pat, std::vector<std::string>* caps = nullptr,
              size_t* end = nullptr);
// re.search: first position where the pattern matches.
bool rx_search(std::string_view s, std::string_view pat, std::vector<std::string>* caps = nullptr,
               size_t start = 0, size_t* mpos = nullptr, size_t* mend = nullptr);

std::string view_handle(const Lines& lines);
std::vector<std::string> cbload(const Lines& lines, const std::string& h, int reg);
std::map<int, std::string> extracts(const IR& ir, const std::string& v);

// sway.py fconst: a float32 constant in LLVM's hexadecimal double form.
std::string fc(double x);
std::string i32c(uint32_t u);  // ground_wet.py i32c: unsigned 32-bit as signed decimal

// sway.py find_paths: PreViewTranslation (reg) -> per axis (translated world, instance, rotated offset).
struct PosPath {
    std::string L;
    std::string tw[3], inst[3], rot[3];
};
std::vector<PosPath> find_paths(const IR& ir, const std::string& V, int reg);

// ground_wet.py check_view_reads: fail closed if a vanilla shader reads a View word in `words`. Returns the number
// of View component reads seen.
int check_view_reads(const IR& ir, const std::vector<int>& words, std::string V = {});
