// Weather Foliage builder: the game's pak (read one file), the shader archive, and our one-file pak (write).
#pragma once
#include "common.hpp"

#include <filesystem>
#include <map>

// Reads one uncompressed, unencrypted file from a version 11 pak (the global shader archive in pakchunk0).
Bytes find_in_pak(const std::filesystem::path& pak, const std::string& relpath);
// True if `pak` is a version 11 pak that holds `relpath` (used before --remove deletes a file).
bool pak_holds(const std::filesystem::path& pak, const std::string& relpath);

Bytes lz4dec(const uint8_t* src, size_t n);

// FSerializedShaderArchive version 2.
struct ShaderEntry {
    uint64_t offset;
    uint32_t size, usize;
    uint8_t freq;
};
struct ShaderArchive {
    size_t ent_p = 0;  // offset of the ShaderEntries count
    size_t base = 0;   // offset of the code bytes
    std::vector<ShaderEntry> entries;
};
ShaderArchive archive_read(const Bytes& data);
// Keeps every original code byte, appends the replacements (uncompressed) in entry order and points their
// entries at them. Other tables unchanged.
Bytes archive_build(const Bytes& data, const std::map<size_t, Bytes>& replacements);

// The whole one-file pak (uncompressed, unencrypted, version 11), as bytes.
Bytes pak_write(const std::string& relpath, const Bytes& data, const std::string& mount = "../../../");
