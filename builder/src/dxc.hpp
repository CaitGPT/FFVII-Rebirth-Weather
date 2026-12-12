// Weather Foliage builder: the DirectX Shader Compiler (dxcompiler.dll: disassembler and assembler; dxil.dll:
// validator and signer), loaded at run time.
#pragma once
#include "common.hpp"

#include <filesystem>
#include <utility>

struct DxcInfo {
    std::filesystem::path folder;
    std::string compiler_version, validator_version;
};

// Loads both DLLs from one folder: the exe's own folder first, then the Windows SDK. Throws Fatal with a
// plain-English message when they are missing.
DxcInfo dxc_load(const std::filesystem::path& exe_dir);

std::string dxc_disassemble(const Bytes& container);
struct DxcResult {
    long status;
    Bytes data;
    std::string msg;
};
DxcResult dxc_assemble(const std::string& ll_text);
DxcResult dxc_validate(const Bytes& container, bool sign);

// DXBC container parts
std::vector<std::pair<std::string, Bytes>> dxbc_parts(const Bytes& c);
Bytes dxbc_build(const std::vector<std::pair<std::string, Bytes>>& parts);
