#pragma once

// ============================================================
// Lamp Framework
// Native Database Layer - Zero-Dependency MongoDB OP_MSG Client
//
// File: runtime/db/mongo_client.hpp
// ============================================================

#include "db/bson.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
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

namespace lamp::db::mongo {

struct MongoError final : std::runtime_error {
    int code = 0;
    MongoError(int err_code, const std::string& msg)
        : std::runtime_error(msg), code(err_code) {}
};

struct MongoUri final {
    std::string host = "127.0.0.1";
    std::uint16_t port = 27017;
    std::string database = "test";

    [[nodiscard]]
    static MongoUri Parse(std::string_view uri) {
        MongoUri out;
        constexpr std::string_view kPrefix = "mongodb://";
        if (uri.rfind(kPrefix, 0) == 0) {
            uri.remove_prefix(kPrefix.size());
        }
        // Strip optional userinfo@
        if (const auto at = uri.find('@'); at != std::string_view::npos) {
            uri.remove_prefix(at + 1);
        }
        // Strip optional ?query
        if (const auto q = uri.find('?'); q != std::string_view::npos) {
            uri = uri.substr(0, q);
        }
        // Split host:port / db
        std::string_view hostport = uri;
        if (const auto slash = uri.find('/'); slash != std::string_view::npos) {
            hostport = uri.substr(0, slash);
            auto db = uri.substr(slash + 1);
            if (!db.empty()) {
                out.database = std::string(db);
            }
        }
        // Handle comma-separated seedlist by taking first host
        if (const auto comma = hostport.find(','); comma != std::string_view::npos) {
            hostport = hostport.substr(0, comma);
        }
        if (const auto colon = hostport.rfind(':'); colon != std::string_view::npos) {
            out.host = std::string(hostport.substr(0, colon));
            const auto port_sv = hostport.substr(colon + 1);
            if (!port_sv.empty()) {
                out.port = static_cast<std::uint16_t>(std::stoi(std::string(port_sv)));
            }
        } else if (!hostport.empty()) {
            out.host = std::string(hostport);
        }
        return out;
    }
};

class MongoClient final {
public:
    MongoClient() = default;

    ~MongoClient() noexcept {
        Disconnect();
    }

    MongoClient(const MongoClient&) = delete;
    MongoClient& operator=(const MongoClient&) = delete;

    void Connect(std::string_view uri_str, std::size_t initial_pool = 2) {
        Disconnect();
        uri_ = MongoUri::Parse(uri_str);

#ifdef _WIN32
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            throw std::runtime_error("WSAStartup failed in MongoClient");
        }
        wsa_initialized_ = true;
#endif

        // Establish initial pooled connections and verify ping
        std::vector<SocketHandle> warmed;
        for (std::size_t i = 0; i < initial_pool; ++i) {
            warmed.push_back(OpenSocket());
        }
        {
            std::lock_guard<std::mutex> lock(pool_mutex_);
            for (auto s : warmed) {
                pool_.push_back(s);
            }
        }

        // Verify connectivity with { ping: 1 }
        bson::BsonDocument cmd;
        cmd.emplace_back("ping", bson::BsonValue(std::int32_t{1}));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));
        (void)RunCommand(cmd);

        connected_.store(true, std::memory_order_release);
    }

    void Disconnect() noexcept {
        connected_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(pool_mutex_);
        while (!pool_.empty()) {
            CloseSocket(pool_.front());
            pool_.pop_front();
        }
#ifdef _WIN32
        if (wsa_initialized_) {
            WSACleanup();
            wsa_initialized_ = false;
        }
#endif
    }

    [[nodiscard]]
    bool IsConnected() const noexcept {
        return connected_.load(std::memory_order_acquire);
    }

    [[nodiscard]]
    const std::string& DatabaseName() const noexcept {
        return uri_.database;
    }

    bson::BsonDocument InsertOne(const std::string& collection, bson::BsonDocument doc) {
        bson::BsonArray docs;
        docs.emplace_back(bson::BsonValue(std::move(doc)));

        bson::BsonDocument cmd;
        cmd.emplace_back("insert", bson::BsonValue(collection));
        cmd.emplace_back("documents", bson::BsonValue(std::move(docs)));
        cmd.emplace_back("ordered", bson::BsonValue(true));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        CheckWriteErrors(resp);
        return resp;
    }

    std::optional<bson::BsonDocument> FindById(
        const std::string& collection,
        std::string_view id_hex
    ) {
        auto oid = bson::ObjectId::FromHex(id_hex);
        if (!oid) return std::nullopt;

        bson::BsonDocument filter;
        filter.emplace_back("_id", bson::BsonValue(*oid));

        bson::BsonDocument cmd;
        cmd.emplace_back("find", bson::BsonValue(collection));
        cmd.emplace_back("filter", bson::BsonValue(std::move(filter)));
        cmd.emplace_back("limit", bson::BsonValue(std::int32_t{1}));
        cmd.emplace_back("singleBatch", bson::BsonValue(true));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        return ExtractFirstBatchDoc(resp);
    }

    std::vector<bson::BsonDocument> Find(
        const std::string& collection,
        bson::BsonDocument filter,
        bson::BsonDocument sort,
        std::int32_t limit
    ) {
        bson::BsonDocument cmd;
        cmd.emplace_back("find", bson::BsonValue(collection));
        cmd.emplace_back("filter", bson::BsonValue(std::move(filter)));
        if (!sort.empty()) {
            cmd.emplace_back("sort", bson::BsonValue(std::move(sort)));
        }
        if (limit > 0) {
            cmd.emplace_back("limit", bson::BsonValue(limit));
        }
        cmd.emplace_back("singleBatch", bson::BsonValue(true));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        return ExtractAllBatchDocs(resp);
    }

    std::int64_t CountDocuments(
        const std::string& collection,
        bson::BsonDocument filter
    ) {
        bson::BsonDocument cmd;
        cmd.emplace_back("count", bson::BsonValue(collection));
        cmd.emplace_back("query", bson::BsonValue(std::move(filter)));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        for (const auto& [k, v] : resp) {
            if (k == "n") {
                return v.AsInt64().value_or(0);
            }
        }
        return 0;
    }

    std::optional<bson::BsonDocument> FindByIdAndUpdate(
        const std::string& collection,
        std::string_view id_hex,
        bson::BsonDocument set_fields,
        bool return_new = true
    ) {
        auto oid = bson::ObjectId::FromHex(id_hex);
        if (!oid) return std::nullopt;

        bson::BsonDocument query;
        query.emplace_back("_id", bson::BsonValue(*oid));

        bson::BsonDocument update;
        update.emplace_back("$set", bson::BsonValue(std::move(set_fields)));

        bson::BsonDocument cmd;
        cmd.emplace_back("findAndModify", bson::BsonValue(collection));
        cmd.emplace_back("query", bson::BsonValue(std::move(query)));
        cmd.emplace_back("update", bson::BsonValue(std::move(update)));
        cmd.emplace_back("new", bson::BsonValue(return_new));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        for (auto& [k, v] : resp) {
            if (k == "value") {
                if (v.IsNull()) return std::nullopt;
                if (v.IsDocument()) return std::get<bson::BsonDocument>(v.data);
            }
        }
        return std::nullopt;
    }

    std::optional<bson::BsonDocument> FindByIdAndDelete(
        const std::string& collection,
        std::string_view id_hex
    ) {
        auto oid = bson::ObjectId::FromHex(id_hex);
        if (!oid) return std::nullopt;

        bson::BsonDocument query;
        query.emplace_back("_id", bson::BsonValue(*oid));

        bson::BsonDocument cmd;
        cmd.emplace_back("findAndModify", bson::BsonValue(collection));
        cmd.emplace_back("query", bson::BsonValue(std::move(query)));
        cmd.emplace_back("remove", bson::BsonValue(true));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));

        auto resp = RunCommand(cmd);
        for (auto& [k, v] : resp) {
            if (k == "value") {
                if (v.IsNull()) return std::nullopt;
                if (v.IsDocument()) return std::get<bson::BsonDocument>(v.data);
            }
        }
        return std::nullopt;
    }

    void CreateIndexes(
        const std::string& collection,
        bson::BsonArray indexes
    ) {
        if (indexes.empty()) return;
        bson::BsonDocument cmd;
        cmd.emplace_back("createIndexes", bson::BsonValue(collection));
        cmd.emplace_back("indexes", bson::BsonValue(std::move(indexes)));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));
        (void)RunCommand(cmd);
    }

    void DropDatabase() {
        bson::BsonDocument cmd;
        cmd.emplace_back("dropDatabase", bson::BsonValue(std::int32_t{1}));
        cmd.emplace_back("$db", bson::BsonValue(uri_.database));
        (void)RunCommand(cmd);
    }

private:
#ifdef _WIN32
    using SocketHandle = SOCKET;
    static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
    using SocketHandle = int;
    static constexpr SocketHandle kInvalidSocket = -1;
#endif

    static void CloseSocket(SocketHandle s) noexcept {
        if (s == kInvalidSocket) return;
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
    }

    SocketHandle OpenSocket() const {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        addrinfo* res = nullptr;
        const std::string port_str = std::to_string(uri_.port);
        if (getaddrinfo(uri_.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
            throw std::runtime_error("Failed to resolve MongoDB host: " + uri_.host);
        }

        SocketHandle sock = kInvalidSocket;
        for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
            sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (sock == kInvalidSocket) continue;
            if (connect(sock, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) {
                break;
            }
            CloseSocket(sock);
            sock = kInvalidSocket;
        }
        freeaddrinfo(res);

        if (sock == kInvalidSocket) {
            throw std::runtime_error("Failed to connect to MongoDB at " + uri_.host + ":" + port_str);
        }

        int nodelay = 1;
#ifdef _WIN32
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
#else
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
#endif
        return sock;
    }

    SocketHandle AcquireSocket() {
        {
            std::lock_guard<std::mutex> lock(pool_mutex_);
            if (!pool_.empty()) {
                SocketHandle s = pool_.back();
                pool_.pop_back();
                return s;
            }
        }
        return OpenSocket();
    }

    void ReleaseSocket(SocketHandle s) noexcept {
        if (s == kInvalidSocket) return;
        std::lock_guard<std::mutex> lock(pool_mutex_);
        if (pool_.size() < 16) {
            pool_.push_back(s);
        } else {
            CloseSocket(s);
        }
    }

    static bool WriteExact(SocketHandle sock, const std::uint8_t* data, std::size_t len) noexcept {
        std::size_t sent = 0;
        while (sent < len) {
#ifdef _WIN32
            const int n = send(sock, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
#else
            const ssize_t n = send(sock, data + sent, len - sent, 0);
#endif
            if (n <= 0) return false;
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    static bool ReadExact(SocketHandle sock, std::uint8_t* data, std::size_t len) noexcept {
        std::size_t recvd = 0;
        while (recvd < len) {
#ifdef _WIN32
            const int n = recv(sock, reinterpret_cast<char*>(data + recvd), static_cast<int>(len - recvd), 0);
#else
            const ssize_t n = recv(sock, data + recvd, len - recvd, 0);
#endif
            if (n <= 0) return false;
            recvd += static_cast<std::size_t>(n);
        }
        return true;
    }

    bson::BsonDocument RunCommand(const bson::BsonDocument& cmd) {
        const std::int32_t req_id = next_req_id_.fetch_add(1, std::memory_order_relaxed);
        const auto bson_bytes = bson::EncodeDocument(cmd);
        const std::uint32_t total_len = static_cast<std::uint32_t>(16 + 4 + 1 + bson_bytes.size());

        std::vector<std::uint8_t> pkt;
        pkt.reserve(total_len);
        bson::detail::AppendU32LE(pkt, total_len);
        bson::detail::AppendU32LE(pkt, static_cast<std::uint32_t>(req_id));
        bson::detail::AppendU32LE(pkt, 0); // responseTo
        bson::detail::AppendU32LE(pkt, 2013); // OP_MSG
        bson::detail::AppendU32LE(pkt, 0); // flagBits
        pkt.push_back(0x00); // Section kind 0 (Body)
        pkt.insert(pkt.end(), bson_bytes.begin(), bson_bytes.end());

        SocketHandle sock = AcquireSocket();
        bool ok_io = WriteExact(sock, pkt.data(), pkt.size());
        std::uint8_t hdr[16]{};
        if (ok_io) {
            ok_io = ReadExact(sock, hdr, 16);
        }
        if (!ok_io) {
            CloseSocket(sock);
            // Retry once on fresh socket
            sock = OpenSocket();
            if (!WriteExact(sock, pkt.data(), pkt.size()) || !ReadExact(sock, hdr, 16)) {
                CloseSocket(sock);
                throw std::runtime_error("MongoDB OP_MSG socket I/O failed");
            }
        }

        const std::int32_t resp_len = bson::detail::ReadI32LE(hdr);
        const std::int32_t resp_opcode = bson::detail::ReadI32LE(hdr + 12);
        if (resp_len < 21 || resp_opcode != 2013) {
            CloseSocket(sock);
            throw std::runtime_error("Invalid MongoDB OP_MSG response header");
        }

        const std::size_t body_len = static_cast<std::size_t>(resp_len - 16);
        std::vector<std::uint8_t> resp_body(body_len);
        if (!ReadExact(sock, resp_body.data(), body_len)) {
            CloseSocket(sock);
            throw std::runtime_error("Truncated MongoDB OP_MSG response body");
        }
        ReleaseSocket(sock);

        // Skip 4-byte flagBits + 1-byte section kind (0x00)
        if (body_len < 10 || resp_body[4] != 0x00) {
            throw std::runtime_error("Unsupported MongoDB OP_MSG response section");
        }
        auto doc = bson::DecodeDocument(resp_body.data() + 5, body_len - 5);
        CheckCommandOk(doc);
        return doc;
    }

    static void CheckCommandOk(const bson::BsonDocument& doc) {
        double ok_val = 0.0;
        int err_code = 0;
        std::string err_msg = "MongoDB command failed";
        for (const auto& [k, v] : doc) {
            if (k == "ok") {
                if (auto* d = std::get_if<double>(&v.data)) ok_val = *d;
                else if (auto i = v.AsInt64()) ok_val = static_cast<double>(*i);
            } else if (k == "code") {
                err_code = static_cast<int>(v.AsInt64().value_or(0));
            } else if (k == "errmsg") {
                if (auto s = v.AsString()) err_msg = std::string(*s);
            }
        }
        if (ok_val == 0.0) {
            throw MongoError(err_code, err_msg);
        }
    }

    static void CheckWriteErrors(const bson::BsonDocument& doc) {
        for (const auto& [k, v] : doc) {
            if (k == "writeErrors" && v.IsArray()) {
                const auto& arr = std::get<bson::BsonArray>(v.data);
                if (!arr.empty() && arr[0].IsDocument()) {
                    const auto& first = std::get<bson::BsonDocument>(arr[0].data);
                    int code = 0;
                    std::string msg = "MongoDB write error";
                    for (const auto& [ek, ev] : first) {
                        if (ek == "code") code = static_cast<int>(ev.AsInt64().value_or(0));
                        else if (ek == "errmsg") {
                            if (auto s = ev.AsString()) msg = std::string(*s);
                        }
                    }
                    throw MongoError(code, msg);
                }
            }
        }
    }

    static std::optional<bson::BsonDocument> ExtractFirstBatchDoc(bson::BsonDocument& resp) {
        for (auto& [k, v] : resp) {
            if (k == "cursor" && v.IsDocument()) {
                auto& cursor = std::get<bson::BsonDocument>(v.data);
                for (auto& [ck, cv] : cursor) {
                    if (ck == "firstBatch" && cv.IsArray()) {
                        auto& arr = std::get<bson::BsonArray>(cv.data);
                        if (!arr.empty() && arr[0].IsDocument()) {
                            return std::move(std::get<bson::BsonDocument>(arr[0].data));
                        }
                    }
                }
            }
        }
        return std::nullopt;
    }

    static std::vector<bson::BsonDocument> ExtractAllBatchDocs(bson::BsonDocument& resp) {
        std::vector<bson::BsonDocument> out;
        for (auto& [k, v] : resp) {
            if (k == "cursor" && v.IsDocument()) {
                auto& cursor = std::get<bson::BsonDocument>(v.data);
                for (auto& [ck, cv] : cursor) {
                    if (ck == "firstBatch" && cv.IsArray()) {
                        auto& arr = std::get<bson::BsonArray>(cv.data);
                        out.reserve(arr.size());
                        for (auto& item : arr) {
                            if (item.IsDocument()) {
                                out.push_back(std::move(std::get<bson::BsonDocument>(item.data)));
                            }
                        }
                    }
                }
            }
        }
        return out;
    }

    MongoUri uri_{};
    std::atomic<bool> connected_{false};
    std::atomic<std::int32_t> next_req_id_{1};
    std::mutex pool_mutex_;
    std::deque<SocketHandle> pool_;
#ifdef _WIN32
    bool wsa_initialized_ = false;
#endif
};

} // namespace lamp::db::mongo
