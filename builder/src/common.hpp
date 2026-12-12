// Weather Foliage builder: shared helpers.
#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

// A shader whose pattern does not match: it stays vanilla, and the build writes no pak (as the Python tool).
struct PatchError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// Not a shader this build changes (the debug colour permutations): left vanilla, not a failure.
struct NotGround : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// Stops the whole run with a message for the player.
struct Fatal : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template <class T> inline T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
template <class T> inline void put(Bytes& b, T v) {
    size_t n = b.size();
    b.resize(n + sizeof(T));
    std::memcpy(b.data() + n, &v, sizeof(T));
}
inline void append(Bytes& b, const void* p, size_t n) {
    b.insert(b.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
}
inline void append(Bytes& b, const Bytes& o) { b.insert(b.end(), o.begin(), o.end()); }

// hash.cpp (Windows CNG)
Bytes sha1(const uint8_t* p, size_t n);
Bytes sha256(const uint8_t* p, size_t n);
std::string hex(const Bytes& b);
inline Bytes sha1(const Bytes& b) { return sha1(b.data(), b.size()); }
inline Bytes sha256(const Bytes& b) { return sha256(b.data(), b.size()); }
