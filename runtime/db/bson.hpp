#pragma once

// ============================================================
// Lamp Framework
// Native Database Layer - Zero-Dependency C++20 BSON Codec
//
// File: runtime/db/bson.hpp
// ============================================================

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace lamp::db::bson {

enum class BsonType : std::uint8_t {
    Double = 0x01,
    Utf8 = 0x02,
    Document = 0x03,
    Array = 0x04,
    ObjectId = 0x07,
    Boolean = 0x08,
    UtcDateTime = 0x09,
    Null = 0x0A,
    Int32 = 0x10,
    Int64 = 0x12,
};

struct ObjectId final {
    std::array<std::uint8_t, 12> bytes{};

    [[nodiscard]]
    static bool IsValidHex(std::string_view hex) noexcept {
        if (hex.size() != 24) return false;
        for (char c : hex) {
            const bool is_hex =
                (c >= '0' && c <= '9') ||
                (c >= 'a' && c <= 'f') ||
                (c >= 'A' && c <= 'F');
            if (!is_hex) return false;
        }
        return true;
    }

    [[nodiscard]]
    static std::optional<ObjectId> FromHex(std::string_view hex) noexcept {
        if (!IsValidHex(hex)) return std::nullopt;
        auto nib = [](char c) -> std::uint8_t {
            if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
            if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
            return static_cast<std::uint8_t>(c - 'A' + 10);
        };
        ObjectId oid;
        for (std::size_t i = 0; i < 12; ++i) {
            oid.bytes[i] = static_cast<std::uint8_t>(
                (nib(hex[i * 2]) << 4U) | nib(hex[i * 2 + 1])
            );
        }
        return oid;
    }

    [[nodiscard]]
    std::string ToHex() const {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out;
        out.resize(24);
        for (std::size_t i = 0; i < 12; ++i) {
            out[i * 2] = kHex[(bytes[i] >> 4U) & 0x0FU];
            out[i * 2 + 1] = kHex[bytes[i] & 0x0FU];
        }
        return out;
    }

    [[nodiscard]]
    static ObjectId Generate() noexcept {
        static const std::array<std::uint8_t, 5> kRandPrefix = [] {
            std::array<std::uint8_t, 5> arr{};
            std::random_device rd;
            for (auto& b : arr) {
                b = static_cast<std::uint8_t>(rd() & 0xFFU);
            }
            return arr;
        }();
        static std::atomic<std::uint32_t> kCounter{[] {
            std::random_device rd;
            return rd() & 0xFFFFFFU;
        }()};

        const auto now_sec = static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count()
        );
        const std::uint32_t seq = kCounter.fetch_add(1, std::memory_order_relaxed) & 0xFFFFFFU;

        ObjectId oid;
        oid.bytes[0] = static_cast<std::uint8_t>((now_sec >> 24U) & 0xFFU);
        oid.bytes[1] = static_cast<std::uint8_t>((now_sec >> 16U) & 0xFFU);
        oid.bytes[2] = static_cast<std::uint8_t>((now_sec >> 8U) & 0xFFU);
        oid.bytes[3] = static_cast<std::uint8_t>(now_sec & 0xFFU);
        for (std::size_t i = 0; i < 5; ++i) {
            oid.bytes[4 + i] = kRandPrefix[i];
        }
        oid.bytes[9] = static_cast<std::uint8_t>((seq >> 16U) & 0xFFU);
        oid.bytes[10] = static_cast<std::uint8_t>((seq >> 8U) & 0xFFU);
        oid.bytes[11] = static_cast<std::uint8_t>(seq & 0xFFU);
        return oid;
    }
};

struct UtcDateTime final {
    std::int64_t ms = 0;

    [[nodiscard]]
    static UtcDateTime Now() noexcept {
        return UtcDateTime{
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count()
        };
    }

    [[nodiscard]]
    std::string ToIso8601() const {
        const std::time_t secs = static_cast<std::time_t>(ms / 1000);
        int millis = static_cast<int>(ms % 1000);
        if (millis < 0) millis += 1000;
        std::tm utc_tm{};
#ifdef _WIN32
        gmtime_s(&utc_tm, &secs);
#else
        gmtime_r(&secs, &utc_tm);
#endif
        char buf[32]{};
        std::snprintf(
            buf,
            sizeof(buf),
            "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
            utc_tm.tm_year + 1900,
            utc_tm.tm_mon + 1,
            utc_tm.tm_mday,
            utc_tm.tm_hour,
            utc_tm.tm_min,
            utc_tm.tm_sec,
            millis
        );
        return std::string(buf);
    }
};

struct BsonValue;
using BsonDocument = std::vector<std::pair<std::string, BsonValue>>;
using BsonArray = std::vector<BsonValue>;

struct BsonValue final {
    using Storage = std::variant<
        std::monostate,
        bool,
        std::int32_t,
        std::int64_t,
        double,
        std::string,
        ObjectId,
        UtcDateTime,
        BsonArray,
        BsonDocument
    >;

    Storage data;

    BsonValue() = default;
    BsonValue(std::nullptr_t) noexcept : data(std::monostate{}) {}
    BsonValue(bool v) noexcept : data(v) {}
    BsonValue(std::int32_t v) noexcept : data(v) {}
    BsonValue(std::int64_t v) noexcept : data(v) {}
    BsonValue(double v) noexcept : data(v) {}
    BsonValue(const char* v) : data(std::string(v ? v : "")) {}
    BsonValue(std::string v) : data(std::move(v)) {}
    BsonValue(std::string_view v) : data(std::string(v)) {}
    BsonValue(ObjectId v) noexcept : data(v) {}
    BsonValue(UtcDateTime v) noexcept : data(v) {}
    BsonValue(BsonArray v) : data(std::move(v)) {}
    BsonValue(BsonDocument v) : data(std::move(v)) {}

    [[nodiscard]] bool IsNull() const noexcept { return std::holds_alternative<std::monostate>(data); }
    [[nodiscard]] bool IsBool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool IsInt32() const noexcept { return std::holds_alternative<std::int32_t>(data); }
    [[nodiscard]] bool IsInt64() const noexcept { return std::holds_alternative<std::int64_t>(data); }
    [[nodiscard]] bool IsDouble() const noexcept { return std::holds_alternative<double>(data); }
    [[nodiscard]] bool IsString() const noexcept { return std::holds_alternative<std::string>(data); }
    [[nodiscard]] bool IsObjectId() const noexcept { return std::holds_alternative<ObjectId>(data); }
    [[nodiscard]] bool IsUtcDateTime() const noexcept { return std::holds_alternative<UtcDateTime>(data); }
    [[nodiscard]] bool IsArray() const noexcept { return std::holds_alternative<BsonArray>(data); }
    [[nodiscard]] bool IsDocument() const noexcept { return std::holds_alternative<BsonDocument>(data); }

    [[nodiscard]] const BsonValue* Find(std::string_view key) const noexcept {
        const auto* doc = std::get_if<BsonDocument>(&data);
        if (!doc) return nullptr;
        for (const auto& [k, v] : *doc) {
            if (k == key) return &v;
        }
        return nullptr;
    }

    [[nodiscard]] std::optional<std::int64_t> AsInt64() const noexcept {
        if (const auto* p = std::get_if<std::int64_t>(&data)) return *p;
        if (const auto* p = std::get_if<std::int32_t>(&data)) return static_cast<std::int64_t>(*p);
        if (const auto* p = std::get_if<double>(&data)) return static_cast<std::int64_t>(*p);
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string_view> AsString() const noexcept {
        if (const auto* p = std::get_if<std::string>(&data)) return std::string_view(*p);
        return std::nullopt;
    }
};

namespace detail {

inline void AppendU32LE(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

inline void PatchU32LE(std::vector<std::uint8_t>& out, std::size_t offset, std::uint32_t v) {
    out[offset + 0] = static_cast<std::uint8_t>(v & 0xFFU);
    out[offset + 1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    out[offset + 2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    out[offset + 3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

inline void AppendU64LE(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
    }
}

inline std::uint32_t ReadU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

inline std::int32_t ReadI32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(ReadU32LE(p));
}

inline std::uint64_t ReadU64LE(const std::uint8_t* p) noexcept {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= (static_cast<std::uint64_t>(p[i]) << (i * 8));
    }
    return v;
}

inline std::int64_t ReadI64LE(const std::uint8_t* p) noexcept {
    return static_cast<std::int64_t>(ReadU64LE(p));
}

inline void AppendCString(std::vector<std::uint8_t>& out, std::string_view s) {
    out.insert(out.end(), s.begin(), s.end());
    out.push_back(0x00);
}

inline void EncodeElement(
    std::vector<std::uint8_t>& out,
    std::string_view key,
    const BsonValue& val
);

inline void EncodeDocumentTo(std::vector<std::uint8_t>& out, const BsonDocument& doc) {
    const std::size_t size_offset = out.size();
    AppendU32LE(out, 0);
    for (const auto& [k, v] : doc) {
        EncodeElement(out, k, v);
    }
    out.push_back(0x00);
    PatchU32LE(out, size_offset, static_cast<std::uint32_t>(out.size() - size_offset));
}

inline void EncodeElement(
    std::vector<std::uint8_t>& out,
    std::string_view key,
    const BsonValue& val
) {
    if (val.IsNull()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Null));
        AppendCString(out, key);
    } else if (val.IsBool()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Boolean));
        AppendCString(out, key);
        out.push_back(std::get<bool>(val.data) ? 0x01 : 0x00);
    } else if (val.IsInt32()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Int32));
        AppendCString(out, key);
        AppendU32LE(out, static_cast<std::uint32_t>(std::get<std::int32_t>(val.data)));
    } else if (val.IsInt64()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Int64));
        AppendCString(out, key);
        AppendU64LE(out, static_cast<std::uint64_t>(std::get<std::int64_t>(val.data)));
    } else if (val.IsDouble()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Double));
        AppendCString(out, key);
        std::uint64_t bits = 0;
        const double d = std::get<double>(val.data);
        std::memcpy(&bits, &d, sizeof(bits));
        AppendU64LE(out, bits);
    } else if (val.IsString()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Utf8));
        AppendCString(out, key);
        const auto& s = std::get<std::string>(val.data);
        AppendU32LE(out, static_cast<std::uint32_t>(s.size() + 1));
        out.insert(out.end(), s.begin(), s.end());
        out.push_back(0x00);
    } else if (val.IsObjectId()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::ObjectId));
        AppendCString(out, key);
        const auto& oid = std::get<ObjectId>(val.data);
        out.insert(out.end(), oid.bytes.begin(), oid.bytes.end());
    } else if (val.IsUtcDateTime()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::UtcDateTime));
        AppendCString(out, key);
        AppendU64LE(out, static_cast<std::uint64_t>(std::get<UtcDateTime>(val.data).ms));
    } else if (val.IsDocument()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Document));
        AppendCString(out, key);
        EncodeDocumentTo(out, std::get<BsonDocument>(val.data));
    } else if (val.IsArray()) {
        out.push_back(static_cast<std::uint8_t>(BsonType::Array));
        AppendCString(out, key);
        const auto& arr = std::get<BsonArray>(val.data);
        const std::size_t size_offset = out.size();
        AppendU32LE(out, 0);
        for (std::size_t i = 0; i < arr.size(); ++i) {
            EncodeElement(out, std::to_string(i), arr[i]);
        }
        out.push_back(0x00);
        PatchU32LE(out, size_offset, static_cast<std::uint32_t>(out.size() - size_offset));
    }
}

inline BsonDocument DecodeDocumentAt(const std::uint8_t* data, std::size_t max_len, std::size_t& offset) {
    if (offset + 5 > max_len) {
        throw std::runtime_error("Truncated BSON document header");
    }
    const std::int32_t doc_len = ReadI32LE(data + offset);
    if (doc_len < 5 || offset + static_cast<std::size_t>(doc_len) > max_len) {
        throw std::runtime_error("Invalid BSON document length");
    }
    const std::size_t end_pos = offset + static_cast<std::size_t>(doc_len);
    offset += 4;

    BsonDocument doc;
    while (offset < end_pos - 1) {
        const std::uint8_t type = data[offset++];
        if (type == 0x00) {
            break;
        }
        const char* key_ptr = reinterpret_cast<const char*>(data + offset);
        const void* nul = std::memchr(key_ptr, '\0', end_pos - offset);
        if (!nul) {
            throw std::runtime_error("Unterminated BSON key");
        }
        const std::size_t key_len = static_cast<const char*>(nul) - key_ptr;
        std::string key(key_ptr, key_len);
        offset += key_len + 1;

        switch (static_cast<BsonType>(type)) {
            case BsonType::Double: {
                if (offset + 8 > end_pos) throw std::runtime_error("Truncated BSON double");
                const std::uint64_t bits = ReadU64LE(data + offset);
                double d = 0.0;
                std::memcpy(&d, &bits, sizeof(d));
                offset += 8;
                doc.emplace_back(std::move(key), BsonValue(d));
                break;
            }
            case BsonType::Utf8: {
                if (offset + 4 > end_pos) throw std::runtime_error("Truncated BSON string len");
                const std::int32_t slen = ReadI32LE(data + offset);
                offset += 4;
                if (slen < 1 || offset + static_cast<std::size_t>(slen) > end_pos) {
                    throw std::runtime_error("Invalid BSON string length");
                }
                std::string s(reinterpret_cast<const char*>(data + offset), static_cast<std::size_t>(slen - 1));
                offset += static_cast<std::size_t>(slen);
                doc.emplace_back(std::move(key), BsonValue(std::move(s)));
                break;
            }
            case BsonType::Document: {
                BsonDocument sub = DecodeDocumentAt(data, end_pos, offset);
                doc.emplace_back(std::move(key), BsonValue(std::move(sub)));
                break;
            }
            case BsonType::Array: {
                BsonDocument sub = DecodeDocumentAt(data, end_pos, offset);
                BsonArray arr;
                arr.reserve(sub.size());
                for (auto& [_, v] : sub) {
                    arr.push_back(std::move(v));
                }
                doc.emplace_back(std::move(key), BsonValue(std::move(arr)));
                break;
            }
            case BsonType::ObjectId: {
                if (offset + 12 > end_pos) throw std::runtime_error("Truncated BSON ObjectId");
                ObjectId oid;
                std::memcpy(oid.bytes.data(), data + offset, 12);
                offset += 12;
                doc.emplace_back(std::move(key), BsonValue(oid));
                break;
            }
            case BsonType::Boolean: {
                if (offset + 1 > end_pos) throw std::runtime_error("Truncated BSON bool");
                const bool b = data[offset++] != 0;
                doc.emplace_back(std::move(key), BsonValue(b));
                break;
            }
            case BsonType::UtcDateTime: {
                if (offset + 8 > end_pos) throw std::runtime_error("Truncated BSON datetime");
                const std::int64_t ms = ReadI64LE(data + offset);
                offset += 8;
                doc.emplace_back(std::move(key), BsonValue(UtcDateTime{ms}));
                break;
            }
            case BsonType::Null: {
                doc.emplace_back(std::move(key), BsonValue(nullptr));
                break;
            }
            case BsonType::Int32: {
                if (offset + 4 > end_pos) throw std::runtime_error("Truncated BSON int32");
                const std::int32_t v = ReadI32LE(data + offset);
                offset += 4;
                doc.emplace_back(std::move(key), BsonValue(v));
                break;
            }
            case BsonType::Int64: {
                if (offset + 8 > end_pos) throw std::runtime_error("Truncated BSON int64");
                const std::int64_t v = ReadI64LE(data + offset);
                offset += 8;
                doc.emplace_back(std::move(key), BsonValue(v));
                break;
            }
            default:
                throw std::runtime_error("Unsupported BSON type: " + std::to_string(type));
        }
    }
    offset = end_pos;
    return doc;
}

} // namespace detail

[[nodiscard]]
inline std::vector<std::uint8_t> EncodeDocument(const BsonDocument& doc) {
    std::vector<std::uint8_t> out;
    out.reserve(128);
    detail::EncodeDocumentTo(out, doc);
    return out;
}

[[nodiscard]]
inline BsonDocument DecodeDocument(const std::uint8_t* data, std::size_t len) {
    std::size_t offset = 0;
    return detail::DecodeDocumentAt(data, len, offset);
}

} // namespace lamp::db::bson
