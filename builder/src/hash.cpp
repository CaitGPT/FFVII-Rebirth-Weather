// SHA-1 (pak index) and SHA-256 (archive check, log) through Windows CNG.
#include "common.hpp"

#include <windows.h>
#include <bcrypt.h>

static Bytes digest(LPCWSTR alg, const uint8_t* p, size_t n) {
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    DWORD len = 0, got = 0;
    if (BCryptOpenAlgorithmProvider(&a, alg, nullptr, 0) != 0) throw Fatal("Windows hashing (CNG) is not available");
    BCryptGetProperty(a, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&len), sizeof(len), &got, 0);
    Bytes out(len);
    if (BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(a, 0);
        throw Fatal("Windows hashing (CNG) failed");
    }
    while (n) {
        ULONG chunk = n > 0x40000000 ? 0x40000000 : static_cast<ULONG>(n);
        BCryptHashData(h, const_cast<PUCHAR>(p), chunk, 0);
        p += chunk;
        n -= chunk;
    }
    BCryptFinishHash(h, out.data(), len, 0);
    BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(a, 0);
    return out;
}

Bytes sha1(const uint8_t* p, size_t n) { return digest(BCRYPT_SHA1_ALGORITHM, p, n); }
Bytes sha256(const uint8_t* p, size_t n) { return digest(BCRYPT_SHA256_ALGORITHM, p, n); }

std::string hex(const Bytes& b) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (uint8_t c : b) {
        s += d[c >> 4];
        s += d[c & 15];
    }
    return s;
}
