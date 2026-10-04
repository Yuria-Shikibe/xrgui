module;
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif

export module mo_yanxi.platform.sha256;
import std;

export namespace mo_yanxi::platform {
using sha256_digest = std::array<std::uint8_t, 32>;

// The caller owns the fixed-size result. Backend state is managed by the native library.
[[nodiscard]] inline sha256_digest sha256(std::span<const std::byte> input) {
#if 0
	constexpr std::array<std::uint32_t, 64> k{
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    std::array<std::uint32_t, 8> state{
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    const auto compress = [&](std::span<const std::byte, 64> block) {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i)
            for (std::size_t j = 0; j < 4; ++j)
                w[i] = (w[i] << 8) | std::to_integer<std::uint32_t>(block[i * 4 + j]);
        for (std::size_t i = 16; i < 64; ++i) {
            const auto x = w[i - 15], y = w[i - 2];
            w[i] = w[i - 16] + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3))
                 + w[i - 7] + (std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10));
        }
        auto [a,b,c,d,e,f,g,h] = state;
        for (std::size_t i = 0; i < 64; ++i) {
            const auto t1 = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25))
                          + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const auto t2 = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22))
                          + ((a & b) ^ (a & c) ^ (b & c));
            h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d;
        state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
    };
    const auto bit_count = static_cast<std::uint64_t>(input.size()) * 8;
    while (input.size() >= 64) {
        compress(input.first<64>());
        input = input.subspan(64);
    }
    std::array<std::byte, 64> tail{};
    std::ranges::copy(input, tail.begin());
    tail[input.size()] = std::byte{0x80};
    if (input.size() >= 56) {
        compress(tail);
        tail.fill(std::byte{});
    }
    for (std::size_t i = 0; i < 8; ++i)
        tail[63 - i] = static_cast<std::byte>(bit_count >> (8 * i));
    compress(tail);
    sha256_digest result{};
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = static_cast<std::uint8_t>(state[i / 4] >> (24 - 8 * (i % 4)));
    return result;
#endif

    sha256_digest result{};
#if defined(_WIN32)
    if (input.size() > std::numeric_limits<ULONG>::max())
        throw std::length_error("SHA-256 input exceeds the native one-shot limit");
    const auto status = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<std::byte*>(input.data())),
        static_cast<ULONG>(input.size()), result.data(), static_cast<ULONG>(result.size()));
    if (status < 0)
        throw std::runtime_error(std::format("SHA-256 failed (NTSTATUS {:#x})", static_cast<std::uint32_t>(status)));
#elif defined(__APPLE__)
    static_assert(CC_SHA256_DIGEST_LENGTH == std::tuple_size_v<sha256_digest>);
    CC_SHA256_CTX context{};
    if (CC_SHA256_Init(&context) != 1)
        throw std::runtime_error("SHA-256 initialization failed");
    while (!input.empty()) {
        const auto size = static_cast<CC_LONG>(std::min(input.size(),
            static_cast<std::size_t>(std::numeric_limits<CC_LONG>::max())));
        if (CC_SHA256_Update(&context, input.data(), size) != 1)
            throw std::runtime_error("SHA-256 update failed");
        input = input.subspan(size);
    }
    if (CC_SHA256_Final(result.data(), &context) != 1)
        throw std::runtime_error("SHA-256 finalization failed");
#else
    static_assert(SHA256_DIGEST_LENGTH == std::tuple_size_v<sha256_digest>);
    if (!SHA256(reinterpret_cast<const unsigned char*>(input.data()), input.size(), result.data()))
        throw std::runtime_error("SHA-256 failed");
#endif
    return result;
}
}
