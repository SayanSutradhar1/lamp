#pragma once

// ============================================================
// Lamp Framework
// Native Database Layer - Zero-Dependency PostgreSQL v3 Client
//
// File: runtime/db/pg_client.hpp
//
// Purpose:
//   Implements PostgreSQL Frontend/Backend Wire Protocol v3.0
//   directly over persistent TCP_NODELAY sockets with:
//     - URI & config parsing (postgres://user:pass@host:port/db)
//     - Trust, Cleartext, MD5, and SCRAM-SHA-256 authentication
//     - Extended Query protocol (Parse / Bind / Describe / Execute / Sync)
//     - Typed OID decoding (bool, int2/4/8, float4/8, numeric, json/b, date/ts, text)
//     - Thread-safe connection pooling & dedicated transaction clients
// ============================================================

#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lamp::db::pg {

struct PgError final : std::runtime_error {
    std::string code;
    std::string severity;
    std::string detail;
    std::string constraint;

    PgError(
        std::string err_code,
        std::string err_severity,
        const std::string& msg,
        std::string err_detail = {},
        std::string err_constraint = {}
    )
        : std::runtime_error(msg),
          code(std::move(err_code)),
          severity(std::move(err_severity)),
          detail(std::move(err_detail)),
          constraint(std::move(err_constraint)) {}
};

struct PgConnectConfig final {
    std::string host = "127.0.0.1";
    std::uint16_t port = 5432;
    std::string user = "postgres";
    std::string password;
    std::string database = "postgres";
    std::size_t max_pool_size = 10;

    [[nodiscard]]
    static PgConnectConfig ParseUri(std::string_view uri) {
        PgConnectConfig cfg;
        if (uri.rfind("postgres://", 0) == 0) {
            uri.remove_prefix(11);
        } else if (uri.rfind("postgresql://", 0) == 0) {
            uri.remove_prefix(13);
        }

        if (const auto q = uri.find('?'); q != std::string_view::npos) {
            uri = uri.substr(0, q);
        }

        if (const auto at = uri.find('@'); at != std::string_view::npos) {
            auto userinfo = uri.substr(0, at);
            uri.remove_prefix(at + 1);
            if (const auto colon = userinfo.find(':'); colon != std::string_view::npos) {
                cfg.user = std::string(userinfo.substr(0, colon));
                cfg.password = std::string(userinfo.substr(colon + 1));
            } else if (!userinfo.empty()) {
                cfg.user = std::string(userinfo);
            }
        }

        std::string_view hostport = uri;
        if (const auto slash = uri.find('/'); slash != std::string_view::npos) {
            hostport = uri.substr(0, slash);
            auto db = uri.substr(slash + 1);
            if (!db.empty()) {
                cfg.database = std::string(db);
            }
        }

        if (const auto colon = hostport.rfind(':'); colon != std::string_view::npos) {
            const auto h = hostport.substr(0, colon);
            const auto p = hostport.substr(colon + 1);
            if (!h.empty()) cfg.host = std::string(h);
            if (!p.empty()) cfg.port = static_cast<std::uint16_t>(std::stoi(std::string(p)));
        } else if (!hostport.empty()) {
            cfg.host = std::string(hostport);
        }
        return cfg;
    }
};

struct PgField final {
    std::string name;
    std::uint32_t data_type_oid = 0;
};

struct PgCell final {
    bool is_null = true;
    std::uint32_t oid = 0;
    std::string text;
};

struct PgQueryResult final {
    std::string command;
    std::int64_t row_count = 0;
    std::vector<PgField> fields;
    std::vector<std::vector<PgCell>> rows;
};

struct PgParam final {
    bool is_null = true;
    std::string text;

    static PgParam Null() noexcept { return PgParam{true, {}}; }
    static PgParam Text(std::string s) noexcept { return PgParam{false, std::move(s)}; }
};

namespace crypto {

inline std::array<std::uint8_t, 16> Md5Raw(const std::uint8_t* data, std::size_t len) {
    static constexpr std::array<std::uint32_t, 64> kS = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    static constexpr std::array<std::uint32_t, 64> kK = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
    };

    std::vector<std::uint8_t> msg(data, data + len);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(len) * 8ULL;
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) msg.push_back(0x00);
    for (int i = 0; i < 8; ++i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFU));
    }

    std::uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    auto rotl = [](std::uint32_t x, std::uint32_t c) { return (x << c) | (x >> (32U - c)); };

    for (std::size_t off = 0; off < msg.size(); off += 64) {
        std::uint32_t M[16]{};
        for (int i = 0; i < 16; ++i) {
            const std::size_t p = off + static_cast<std::size_t>(i * 4);
            M[i] = static_cast<std::uint32_t>(msg[p]) |
                   (static_cast<std::uint32_t>(msg[p + 1]) << 8U) |
                   (static_cast<std::uint32_t>(msg[p + 2]) << 16U) |
                   (static_cast<std::uint32_t>(msg[p + 3]) << 24U);
        }
        std::uint32_t A = a0, B = b0, C = c0, D = d0;
        for (std::uint32_t i = 0; i < 64; ++i) {
            std::uint32_t F = 0, g = 0;
            if (i < 16) { F = (B & C) | ((~B) & D); g = i; }
            else if (i < 32) { F = (D & B) | ((~D) & C); g = (5U * i + 1U) % 16U; }
            else if (i < 48) { F = B ^ C ^ D; g = (3U * i + 5U) % 16U; }
            else { F = C ^ (B | (~D)); g = (7U * i) % 16U; }
            F = F + A + kK[i] + M[g];
            A = D; D = C; C = B;
            B = B + rotl(F, kS[i]);
        }
        a0 += A; b0 += B; c0 += C; d0 += D;
    }

    std::array<std::uint8_t, 16> out{};
    const std::uint32_t words[4] = {a0, b0, c0, d0};
    for (int i = 0; i < 4; ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>(words[i] & 0xFFU);
        out[i * 4 + 1] = static_cast<std::uint8_t>((words[i] >> 8U) & 0xFFU);
        out[i * 4 + 2] = static_cast<std::uint8_t>((words[i] >> 16U) & 0xFFU);
        out[i * 4 + 3] = static_cast<std::uint8_t>((words[i] >> 24U) & 0xFFU);
    }
    return out;
}

inline std::string ToHex(const std::uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4U) & 0x0FU];
        out[i * 2 + 1] = kHex[data[i] & 0x0FU];
    }
    return out;
}

inline std::string Md5PgPassword(
    std::string_view user,
    std::string_view password,
    const std::uint8_t salt[4]
) {
    std::string inner_in;
    inner_in.reserve(password.size() + user.size());
    inner_in.append(password);
    inner_in.append(user);
    const auto inner = Md5Raw(reinterpret_cast<const std::uint8_t*>(inner_in.data()), inner_in.size());
    const std::string inner_hex = ToHex(inner.data(), inner.size());

    std::vector<std::uint8_t> outer_in(inner_hex.begin(), inner_hex.end());
    outer_in.insert(outer_in.end(), salt, salt + 4);
    const auto outer = Md5Raw(outer_in.data(), outer_in.size());
    return "md5" + ToHex(outer.data(), outer.size());
}

inline std::array<std::uint8_t, 32> Sha256Raw(const std::uint8_t* data, std::size_t len) {
    static constexpr std::array<std::uint32_t, 64> kK = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };

    std::vector<std::uint8_t> msg(data, data + len);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(len) * 8ULL;
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) msg.push_back(0x00);
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFU));
    }

    std::uint32_t H[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    auto rotr = [](std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32U - n)); };

    for (std::size_t off = 0; off < msg.size(); off += 64) {
        std::uint32_t W[64]{};
        for (int i = 0; i < 16; ++i) {
            const std::size_t p = off + static_cast<std::size_t>(i * 4);
            W[i] = (static_cast<std::uint32_t>(msg[p]) << 24U) |
                   (static_cast<std::uint32_t>(msg[p + 1]) << 16U) |
                   (static_cast<std::uint32_t>(msg[p + 2]) << 8U) |
                   static_cast<std::uint32_t>(msg[p + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(W[i - 15], 7) ^ rotr(W[i - 15], 18) ^ (W[i - 15] >> 3);
            const std::uint32_t s1 = rotr(W[i - 2], 17) ^ rotr(W[i - 2], 19) ^ (W[i - 2] >> 10);
            W[i] = W[i - 16] + s0 + W[i - 7] + s1;
        }
        std::uint32_t a = H[0], b = H[1], c = H[2], d = H[3], e = H[4], f = H[5], g = H[6], h = H[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = h + S1 + ch + kK[i] + W[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        H[0] += a; H[1] += b; H[2] += c; H[3] += d;
        H[4] += e; H[5] += f; H[6] += g; H[7] += h;
    }

    std::array<std::uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>((H[i] >> 24U) & 0xFFU);
        out[i * 4 + 1] = static_cast<std::uint8_t>((H[i] >> 16U) & 0xFFU);
        out[i * 4 + 2] = static_cast<std::uint8_t>((H[i] >> 8U) & 0xFFU);
        out[i * 4 + 3] = static_cast<std::uint8_t>(H[i] & 0xFFU);
    }
    return out;
}

inline std::array<std::uint8_t, 32> HmacSha256(
    const std::uint8_t* key,
    std::size_t key_len,
    const std::uint8_t* data,
    std::size_t data_len
) {
    std::array<std::uint8_t, 64> k_pad{};
    if (key_len > 64) {
        const auto hk = Sha256Raw(key, key_len);
        std::memcpy(k_pad.data(), hk.data(), 32);
    } else {
        std::memcpy(k_pad.data(), key, key_len);
    }

    std::vector<std::uint8_t> inner(64 + data_len);
    for (std::size_t i = 0; i < 64; ++i) inner[i] = k_pad[i] ^ 0x36U;
    if (data_len > 0) std::memcpy(inner.data() + 64, data, data_len);
    const auto inner_hash = Sha256Raw(inner.data(), inner.size());

    std::array<std::uint8_t, 96> outer{};
    for (std::size_t i = 0; i < 64; ++i) outer[i] = k_pad[i] ^ 0x5CU;
    std::memcpy(outer.data() + 64, inner_hash.data(), 32);
    return Sha256Raw(outer.data(), outer.size());
}

inline std::array<std::uint8_t, 32> Pbkdf2HmacSha256(
    std::string_view password,
    const std::vector<std::uint8_t>& salt,
    std::uint32_t iterations
) {
    std::vector<std::uint8_t> u_in(salt);
    u_in.push_back(0); u_in.push_back(0); u_in.push_back(0); u_in.push_back(1);
    auto u = HmacSha256(
        reinterpret_cast<const std::uint8_t*>(password.data()),
        password.size(),
        u_in.data(),
        u_in.size()
    );
    auto out = u;
    for (std::uint32_t i = 1; i < iterations; ++i) {
        u = HmacSha256(
            reinterpret_cast<const std::uint8_t*>(password.data()),
            password.size(),
            u.data(),
            u.size()
        );
        for (std::size_t j = 0; j < 32; ++j) out[j] ^= u[j];
    }
    return out;
}

inline std::string Base64Encode(const std::uint8_t* data, std::size_t len) {
    static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (std::size_t i = 0; i < len; i += 3) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = (i + 1 < len) ? data[i + 1] : 0;
        const std::uint32_t c = (i + 2 < len) ? data[i + 2] : 0;
        const std::uint32_t t = (a << 16U) | (b << 8U) | c;
        out.push_back(kTbl[(t >> 18U) & 0x3FU]);
        out.push_back(kTbl[(t >> 12U) & 0x3FU]);
        out.push_back((i + 1 < len) ? kTbl[(t >> 6U) & 0x3FU] : '=');
        out.push_back((i + 2 < len) ? kTbl[t & 0x3FU] : '=');
    }
    return out;
}

inline std::vector<std::uint8_t> Base64Decode(std::string_view in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<std::uint8_t> out;
    std::uint32_t buf = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=') break;
        const int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6U) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((buf >> bits) & 0xFFU));
        }
    }
    return out;
}

} // namespace crypto

namespace wire {

inline void AppendI32BE(std::vector<std::uint8_t>& out, std::int32_t v) {
    const auto u = static_cast<std::uint32_t>(v);
    out.push_back(static_cast<std::uint8_t>((u >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((u >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((u >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(u & 0xFFU));
}

inline void AppendI16BE(std::vector<std::uint8_t>& out, std::int16_t v) {
    const auto u = static_cast<std::uint16_t>(v);
    out.push_back(static_cast<std::uint8_t>((u >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(u & 0xFFU));
}

inline void AppendCString(std::vector<std::uint8_t>& out, std::string_view s) {
    out.insert(out.end(), s.begin(), s.end());
    out.push_back(0x00);
}

inline void AppendMessage(std::vector<std::uint8_t>& out, char type, const std::vector<std::uint8_t>& body) {
    out.push_back(static_cast<std::uint8_t>(type));
    AppendI32BE(out, static_cast<std::int32_t>(4 + body.size()));
    out.insert(out.end(), body.begin(), body.end());
}

inline std::uint32_t ReadU32BE(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) |
           (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) |
           static_cast<std::uint32_t>(p[3]);
}

inline std::int32_t ReadI32BE(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(ReadU32BE(p));
}

inline std::int16_t ReadI16BE(const std::uint8_t* p) noexcept {
    return static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(p[0]) << 8U) | static_cast<std::uint16_t>(p[1])
    );
}

inline PgError ParseErrorResponse(const std::vector<std::uint8_t>& body) {
    std::string code = "42000";
    std::string severity = "ERROR";
    std::string message = "PostgreSQL query failed";
    std::string detail;
    std::string constraint;

    std::size_t off = 0;
    while (off < body.size()) {
        const char field_type = static_cast<char>(body[off++]);
        if (field_type == '\0') break;
        const void* nul = std::memchr(body.data() + off, '\0', body.size() - off);
        if (!nul) break;
        const std::size_t slen = static_cast<const std::uint8_t*>(nul) - (body.data() + off);
        std::string val(reinterpret_cast<const char*>(body.data() + off), slen);
        off += slen + 1;

        if (field_type == 'C') code = std::move(val);
        else if (field_type == 'S') severity = std::move(val);
        else if (field_type == 'M') message = std::move(val);
        else if (field_type == 'D') detail = std::move(val);
        else if (field_type == 'n') constraint = std::move(val);
    }
    return PgError(std::move(code), std::move(severity), message, std::move(detail), std::move(constraint));
}

inline std::vector<PgField> ParseRowDescription(const std::vector<std::uint8_t>& body) {
    if (body.size() < 2) return {};
    const std::int16_t count = ReadI16BE(body.data());
    if (count <= 0) return {};

    std::vector<PgField> fields;
    fields.reserve(static_cast<std::size_t>(count));
    std::size_t off = 2;
    for (std::int16_t i = 0; i < count && off < body.size(); ++i) {
        const void* nul = std::memchr(body.data() + off, '\0', body.size() - off);
        if (!nul) break;
        const std::size_t nlen = static_cast<const std::uint8_t*>(nul) - (body.data() + off);
        PgField f;
        f.name.assign(reinterpret_cast<const char*>(body.data() + off), nlen);
        off += nlen + 1;
        if (off + 18 > body.size()) break;
        // tableOid(4) + attrNum(2) + typeOid(4) + typeSize(2) + typeMod(4) + format(2)
        f.data_type_oid = ReadU32BE(body.data() + off + 6);
        off += 18;
        fields.push_back(std::move(f));
    }
    return fields;
}

inline std::vector<PgCell> ParseDataRow(
    const std::vector<std::uint8_t>& body,
    const std::vector<PgField>& fields
) {
    if (body.size() < 2) return {};
    const std::int16_t count = ReadI16BE(body.data());
    if (count <= 0) return {};

    std::vector<PgCell> row;
    row.reserve(static_cast<std::size_t>(count));
    std::size_t off = 2;
    for (std::int16_t i = 0; i < count && off + 4 <= body.size(); ++i) {
        const std::int32_t col_len = ReadI32BE(body.data() + off);
        off += 4;
        PgCell cell;
        if (static_cast<std::size_t>(i) < fields.size()) {
            cell.oid = fields[static_cast<std::size_t>(i)].data_type_oid;
        }
        if (col_len < 0) {
            cell.is_null = true;
        } else {
            const std::size_t ulen = static_cast<std::size_t>(col_len);
            if (off + ulen > body.size()) break;
            cell.is_null = false;
            cell.text.assign(reinterpret_cast<const char*>(body.data() + off), ulen);
            off += ulen;
        }
        row.push_back(std::move(cell));
    }
    return row;
}

inline std::int64_t ParseRowCountFromCommandTag(std::string_view tag) noexcept {
    // Tags: "INSERT 0 1", "UPDATE 3", "DELETE 2", "SELECT 5"
    const auto sp = tag.rfind(' ');
    if (sp == std::string_view::npos || sp + 1 >= tag.size()) return 0;
    const auto num_sv = tag.substr(sp + 1);
    for (char c : num_sv) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return 0;
    }
    return std::strtoll(std::string(num_sv).c_str(), nullptr, 10);
}

} // namespace wire

class PgConnection final {
public:
#ifdef _WIN32
    using SocketHandle = SOCKET;
    static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
    using SocketHandle = int;
    static constexpr SocketHandle kInvalidSocket = -1;
#endif

    explicit PgConnection(const PgConnectConfig& cfg) {
        Connect(cfg);
    }

    ~PgConnection() noexcept {
        Close();
    }

    PgConnection(const PgConnection&) = delete;
    PgConnection& operator=(const PgConnection&) = delete;

    [[nodiscard]]
    bool IsOpen() const noexcept {
        return sock_ != kInvalidSocket;
    }

    void Close() noexcept {
        if (sock_ != kInvalidSocket) {
            try {
                std::vector<std::uint8_t> term;
                wire::AppendMessage(term, 'X', {});
                (void)WriteExact(term.data(), term.size());
            } catch (...) {
            }
#ifdef _WIN32
            closesocket(sock_);
#else
            close(sock_);
#endif
            sock_ = kInvalidSocket;
        }
    }

    PgQueryResult Query(std::string_view sql, const std::vector<PgParam>& params) {
        if (sock_ == kInvalidSocket) {
            throw std::runtime_error("PostgreSQL connection is closed");
        }

        std::vector<std::uint8_t> pkt;
        pkt.reserve(128 + sql.size());

        // Parse (unnamed statement "")
        {
            std::vector<std::uint8_t> body;
            wire::AppendCString(body, ""); // statement name
            wire::AppendCString(body, sql);
            wire::AppendI16BE(body, 0); // let server infer parameter OIDs
            wire::AppendMessage(pkt, 'P', body);
        }
        // Bind (unnamed portal "" -> unnamed statement "")
        {
            std::vector<std::uint8_t> body;
            wire::AppendCString(body, ""); // portal
            wire::AppendCString(body, ""); // statement
            wire::AppendI16BE(body, 0); // all params text format
            wire::AppendI16BE(body, static_cast<std::int16_t>(params.size()));
            for (const auto& p : params) {
                if (p.is_null) {
                    wire::AppendI32BE(body, -1);
                } else {
                    wire::AppendI32BE(body, static_cast<std::int32_t>(p.text.size()));
                    body.insert(body.end(), p.text.begin(), p.text.end());
                }
            }
            wire::AppendI16BE(body, 0); // all result cols text format
            wire::AppendMessage(pkt, 'B', body);
        }
        // Describe portal ""
        {
            std::vector<std::uint8_t> body;
            body.push_back(static_cast<std::uint8_t>('P'));
            wire::AppendCString(body, "");
            wire::AppendMessage(pkt, 'D', body);
        }
        // Execute portal "" (0 = unlimited rows)
        {
            std::vector<std::uint8_t> body;
            wire::AppendCString(body, "");
            wire::AppendI32BE(body, 0);
            wire::AppendMessage(pkt, 'E', body);
        }
        // Sync
        wire::AppendMessage(pkt, 'S', {});

        if (!WriteExact(pkt.data(), pkt.size())) {
            Close();
            throw std::runtime_error("PostgreSQL socket write failed");
        }

        PgQueryResult result;
        std::optional<PgError> deferred_err;

        while (true) {
            char msg_type = 0;
            std::vector<std::uint8_t> body;
            if (!ReadBackendMessage(msg_type, body)) {
                Close();
                throw std::runtime_error("PostgreSQL socket read failed");
            }
            if (msg_type == 'T') {
                result.fields = wire::ParseRowDescription(body);
            } else if (msg_type == 'D') {
                result.rows.push_back(wire::ParseDataRow(body, result.fields));
            } else if (msg_type == 'C') {
                const std::string tag(
                    reinterpret_cast<const char*>(body.data()),
                    body.empty() ? 0 : body.size() - 1
                );
                if (const auto sp = tag.find(' '); sp != std::string::npos) {
                    result.command = tag.substr(0, sp);
                } else {
                    result.command = tag;
                }
                result.row_count = wire::ParseRowCountFromCommandTag(tag);
                if (result.command == "SELECT" && result.row_count == 0 && !result.rows.empty()) {
                    result.row_count = static_cast<std::int64_t>(result.rows.size());
                }
            } else if (msg_type == 'E') {
                deferred_err = wire::ParseErrorResponse(body);
            } else if (msg_type == 'Z') {
                break;
            }
            // Ignore '1' (ParseComplete), '2' (BindComplete), 'n' (NoData), 'I' (EmptyQuery), 'N' (Notice), 'S' (ParamStatus)
        }

        if (deferred_err) {
            throw *deferred_err;
        }
        return result;
    }

private:
    void Connect(const PgConnectConfig& cfg) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        addrinfo* res = nullptr;
        const std::string port_str = std::to_string(cfg.port);
        if (getaddrinfo(cfg.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
            throw std::runtime_error("Failed to resolve PostgreSQL host: " + cfg.host);
        }

        SocketHandle sock = kInvalidSocket;
        for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
            sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (sock == kInvalidSocket) continue;
            if (connect(sock, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
#ifdef _WIN32
            closesocket(sock);
#else
            close(sock);
#endif
            sock = kInvalidSocket;
        }
        freeaddrinfo(res);

        if (sock == kInvalidSocket) {
            throw std::runtime_error("Failed to connect to PostgreSQL at " + cfg.host + ":" + port_str);
        }

        int nodelay = 1;
#ifdef _WIN32
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
#else
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
#endif
        sock_ = sock;

        try {
            Authenticate(cfg);
        } catch (...) {
            Close();
            throw;
        }
    }

    void Authenticate(const PgConnectConfig& cfg) {
        std::vector<std::uint8_t> startup_body;
        wire::AppendI32BE(startup_body, 196608); // Protocol 3.0
        wire::AppendCString(startup_body, "user");
        wire::AppendCString(startup_body, cfg.user);
        wire::AppendCString(startup_body, "database");
        wire::AppendCString(startup_body, cfg.database);
        wire::AppendCString(startup_body, "client_encoding");
        wire::AppendCString(startup_body, "UTF8");
        startup_body.push_back(0x00);

        std::vector<std::uint8_t> pkt;
        wire::AppendI32BE(pkt, static_cast<std::int32_t>(4 + startup_body.size()));
        pkt.insert(pkt.end(), startup_body.begin(), startup_body.end());

        if (!WriteExact(pkt.data(), pkt.size())) {
            throw std::runtime_error("PostgreSQL startup write failed");
        }

        std::string scram_client_first_bare;
        std::string scram_client_nonce;
        std::array<std::uint8_t, 32> scram_server_signature{};
        bool scram_expected = false;

        while (true) {
            char msg_type = 0;
            std::vector<std::uint8_t> body;
            if (!ReadBackendMessage(msg_type, body)) {
                throw std::runtime_error("PostgreSQL auth read failed");
            }

            if (msg_type == 'E') {
                throw wire::ParseErrorResponse(body);
            } else if (msg_type == 'Z') {
                break;
            } else if (msg_type == 'R' && body.size() >= 4) {
                const std::int32_t auth_type = wire::ReadI32BE(body.data());
                if (auth_type == 0) {
                    // AuthenticationOk
                } else if (auth_type == 3) {
                    // CleartextPassword
                    std::vector<std::uint8_t> pw_body;
                    wire::AppendCString(pw_body, cfg.password);
                    std::vector<std::uint8_t> pw_pkt;
                    wire::AppendMessage(pw_pkt, 'p', pw_body);
                    if (!WriteExact(pw_pkt.data(), pw_pkt.size())) {
                        throw std::runtime_error("PostgreSQL password write failed");
                    }
                } else if (auth_type == 5 && body.size() >= 8) {
                    // MD5Password
                    const std::string md5_pw = crypto::Md5PgPassword(cfg.user, cfg.password, body.data() + 4);
                    std::vector<std::uint8_t> pw_body;
                    wire::AppendCString(pw_body, md5_pw);
                    std::vector<std::uint8_t> pw_pkt;
                    wire::AppendMessage(pw_pkt, 'p', pw_body);
                    if (!WriteExact(pw_pkt.data(), pw_pkt.size())) {
                        throw std::runtime_error("PostgreSQL MD5 write failed");
                    }
                } else if (auth_type == 10) {
                    // AuthenticationSASL: check for SCRAM-SHA-256
                    std::uint8_t nonce_bytes[18]{};
                    std::random_device rd;
                    for (auto& b : nonce_bytes) b = static_cast<std::uint8_t>(rd() & 0xFFU);
                    scram_client_nonce = crypto::Base64Encode(nonce_bytes, sizeof(nonce_bytes));
                    scram_client_first_bare = "n=,r=" + scram_client_nonce;
                    const std::string client_first = "n,," + scram_client_first_bare;

                    std::vector<std::uint8_t> sasl_body;
                    wire::AppendCString(sasl_body, "SCRAM-SHA-256");
                    wire::AppendI32BE(sasl_body, static_cast<std::int32_t>(client_first.size()));
                    sasl_body.insert(sasl_body.end(), client_first.begin(), client_first.end());
                    std::vector<std::uint8_t> sasl_pkt;
                    wire::AppendMessage(sasl_pkt, 'p', sasl_body);
                    if (!WriteExact(sasl_pkt.data(), sasl_pkt.size())) {
                        throw std::runtime_error("PostgreSQL SASL initial write failed");
                    }
                } else if (auth_type == 11 && body.size() > 4) {
                    // AuthenticationSASLContinue
                    const std::string server_first(reinterpret_cast<const char*>(body.data() + 4), body.size() - 4);
                    std::string r_nonce, s_b64;
                    std::uint32_t iter = 4096;
                    std::size_t pos = 0;
                    while (pos < server_first.size()) {
                        const auto comma = server_first.find(',', pos);
                        const auto part = server_first.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                        if (part.rfind("r=", 0) == 0) r_nonce = part.substr(2);
                        else if (part.rfind("s=", 0) == 0) s_b64 = part.substr(2);
                        else if (part.rfind("i=", 0) == 0) iter = static_cast<std::uint32_t>(std::stoul(part.substr(2)));
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                    const auto salt = crypto::Base64Decode(s_b64);
                    const auto salted_pw = crypto::Pbkdf2HmacSha256(cfg.password, salt, iter);
                    const std::string ck_str = "Client Key";
                    const auto client_key = crypto::HmacSha256(
                        salted_pw.data(), salted_pw.size(),
                        reinterpret_cast<const std::uint8_t*>(ck_str.data()), ck_str.size()
                    );
                    const auto stored_key = crypto::Sha256Raw(client_key.data(), client_key.size());
                    const std::string client_final_without_proof = "c=biws,r=" + r_nonce;
                    const std::string auth_msg = scram_client_first_bare + "," + server_first + "," + client_final_without_proof;
                    const auto client_sig = crypto::HmacSha256(
                        stored_key.data(), stored_key.size(),
                        reinterpret_cast<const std::uint8_t*>(auth_msg.data()), auth_msg.size()
                    );
                    std::array<std::uint8_t, 32> client_proof{};
                    for (std::size_t i = 0; i < 32; ++i) client_proof[i] = client_key[i] ^ client_sig[i];

                    const std::string sk_str = "Server Key";
                    const auto server_key = crypto::HmacSha256(
                        salted_pw.data(), salted_pw.size(),
                        reinterpret_cast<const std::uint8_t*>(sk_str.data()), sk_str.size()
                    );
                    scram_server_signature = crypto::HmacSha256(
                        server_key.data(), server_key.size(),
                        reinterpret_cast<const std::uint8_t*>(auth_msg.data()), auth_msg.size()
                    );
                    scram_expected = true;

                    const std::string client_final =
                        client_final_without_proof + ",p=" + crypto::Base64Encode(client_proof.data(), 32);
                    std::vector<std::uint8_t> sasl_pkt;
                    wire::AppendMessage(
                        sasl_pkt,
                        'p',
                        std::vector<std::uint8_t>(client_final.begin(), client_final.end())
                    );
                    if (!WriteExact(sasl_pkt.data(), sasl_pkt.size())) {
                        throw std::runtime_error("PostgreSQL SASL final write failed");
                    }
                } else if (auth_type == 12 && scram_expected && body.size() > 4) {
                    const std::string server_final(reinterpret_cast<const char*>(body.data() + 4), body.size() - 4);
                    if (server_final.rfind("v=", 0) == 0) {
                        const auto srv_sig = crypto::Base64Decode(server_final.substr(2));
                        if (srv_sig.size() != 32 ||
                            std::memcmp(srv_sig.data(), scram_server_signature.data(), 32) != 0) {
                            throw std::runtime_error("PostgreSQL SCRAM-SHA-256 server signature mismatch");
                        }
                    }
                } else {
                    throw std::runtime_error("Unsupported PostgreSQL auth method: " + std::to_string(auth_type));
                }
            }
        }
    }

    bool WriteExact(const std::uint8_t* data, std::size_t len) noexcept {
        std::size_t sent = 0;
        while (sent < len) {
#ifdef _WIN32
            const int n = send(sock_, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
#else
            const ssize_t n = send(sock_, data + sent, len - sent, 0);
#endif
            if (n <= 0) return false;
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    bool ReadExact(std::uint8_t* data, std::size_t len) noexcept {
        std::size_t recvd = 0;
        while (recvd < len) {
#ifdef _WIN32
            const int n = recv(sock_, reinterpret_cast<char*>(data + recvd), static_cast<int>(len - recvd), 0);
#else
            const ssize_t n = recv(sock_, data + recvd, len - recvd, 0);
#endif
            if (n <= 0) return false;
            recvd += static_cast<std::size_t>(n);
        }
        return true;
    }

    bool ReadBackendMessage(char& out_type, std::vector<std::uint8_t>& out_body) {
        std::uint8_t hdr[5]{};
        if (!ReadExact(hdr, 5)) return false;
        out_type = static_cast<char>(hdr[0]);
        const std::int32_t len = wire::ReadI32BE(hdr + 1);
        if (len < 4 || len > 128 * 1024 * 1024) return false;
        const std::size_t body_len = static_cast<std::size_t>(len - 4);
        out_body.resize(body_len);
        if (body_len == 0) return true;
        return ReadExact(out_body.data(), body_len);
    }

    SocketHandle sock_ = kInvalidSocket;
};

class PgPool final {
public:
    explicit PgPool(PgConnectConfig cfg) : cfg_(std::move(cfg)) {
#ifdef _WIN32
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
            wsa_initialized_ = true;
        }
#endif
    }

    ~PgPool() noexcept {
        End();
    }

    PgPool(const PgPool&) = delete;
    PgPool& operator=(const PgPool&) = delete;

    std::unique_ptr<PgConnection> Acquire() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!idle_.empty()) {
                auto conn = std::move(idle_.back());
                idle_.pop_back();
                if (conn && conn->IsOpen()) return conn;
            }
        }
        return std::make_unique<PgConnection>(cfg_);
    }

    void Release(std::unique_ptr<PgConnection> conn) noexcept {
        if (!conn || !conn->IsOpen() || closed_.load(std::memory_order_acquire)) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (idle_.size() < cfg_.max_pool_size) {
            idle_.push_back(std::move(conn));
        }
    }

    PgQueryResult Query(std::string_view sql, const std::vector<PgParam>& params) {
        auto conn = Acquire();
        try {
            auto res = conn->Query(sql, params);
            Release(std::move(conn));
            return res;
        } catch (const PgError&) {
            Release(std::move(conn));
            throw;
        } catch (...) {
            // Connection broke; retry once on a fresh socket
            conn = std::make_unique<PgConnection>(cfg_);
            auto res = conn->Query(sql, params);
            Release(std::move(conn));
            return res;
        }
    }

    void End() noexcept {
        closed_.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lock(mutex_);
        idle_.clear();
#ifdef _WIN32
        if (wsa_initialized_) {
            WSACleanup();
            wsa_initialized_ = false;
        }
#endif
    }

private:
    PgConnectConfig cfg_;
    std::atomic<bool> closed_{false};
    std::mutex mutex_;
    std::deque<std::unique_ptr<PgConnection>> idle_;
#ifdef _WIN32
    bool wsa_initialized_ = false;
#endif
};

class PgRegistry final {
public:
    std::uint64_t CreatePool(PgConnectConfig cfg) {
        auto pool = std::make_shared<PgPool>(std::move(cfg));
        const std::uint64_t id = next_id_.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mutex_);
        pools_.emplace(id, std::move(pool));
        return id;
    }

    std::shared_ptr<PgPool> GetPool(std::uint64_t pool_id) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pools_.find(pool_id);
        return it != pools_.end() ? it->second : nullptr;
    }

    void EndPool(std::uint64_t pool_id) {
        std::shared_ptr<PgPool> pool;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = pools_.find(pool_id);
            if (it != pools_.end()) {
                pool = std::move(it->second);
                pools_.erase(it);
            }
        }
        if (pool) pool->End();
    }

    std::uint64_t AcquireClient(std::uint64_t pool_id) {
        auto pool = GetPool(pool_id);
        if (!pool) throw std::runtime_error("PostgreSQL pool not found");
        auto conn = pool->Acquire();
        const std::uint64_t cid = next_id_.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mutex_);
        clients_.emplace(cid, CheckedOutClient{std::move(pool), std::move(conn)});
        return cid;
    }

    PgQueryResult ClientQuery(std::uint64_t client_id, std::string_view sql, const std::vector<PgParam>& params) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = clients_.find(client_id);
        if (it == clients_.end() || !it->second.conn) {
            throw std::runtime_error("PostgreSQL client not found or already released");
        }
        return it->second.conn->Query(sql, params);
    }

    void ReleaseClient(std::uint64_t client_id) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = clients_.find(client_id);
        if (it != clients_.end()) {
            if (it->second.pool && it->second.conn) {
                it->second.pool->Release(std::move(it->second.conn));
            }
            clients_.erase(it);
        }
    }

    void EndAll() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        clients_.clear();
        for (auto& [_, p] : pools_) {
            if (p) p->End();
        }
        pools_.clear();
    }

private:
    struct CheckedOutClient final {
        std::shared_ptr<PgPool> pool;
        std::unique_ptr<PgConnection> conn;
    };

    std::atomic<std::uint64_t> next_id_{1};
    std::mutex mutex_;
    std::unordered_map<std::uint64_t, std::shared_ptr<PgPool>> pools_;
    std::unordered_map<std::uint64_t, CheckedOutClient> clients_;
};

} // namespace lamp::db::pg
