#include "db/pg_client.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace lamp::db::pg;

int main() {
    // 1. URI parsing
    const auto cfg = PgConnectConfig::ParseUri("postgresql://alice:s3cr3t@db.internal:5433/app_db?sslmode=disable");
    assert(cfg.user == "alice");
    assert(cfg.password == "s3cr3t");
    assert(cfg.host == "db.internal");
    assert(cfg.port == 5433);
    assert(cfg.database == "app_db");

    // 2. MD5 PostgreSQL password hashing (RFC 1321)
    const std::uint8_t salt[4] = {0x12, 0x34, 0x56, 0x78};
    const std::string md5_pw = crypto::Md5PgPassword("postgres", "secret", salt);
    assert(md5_pw.rfind("md5", 0) == 0);
    assert(md5_pw.size() == 35);

    // 3. SHA-256 known test vector: SHA256("abc") = ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
    const auto sha = crypto::Sha256Raw(reinterpret_cast<const std::uint8_t*>("abc"), 3);
    assert(crypto::ToHex(sha.data(), sha.size()) ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // 4. Base64 round-trip
    const std::vector<std::uint8_t> raw = {0x01, 0x02, 0x03, 0xfe, 0xff};
    const std::string b64 = crypto::Base64Encode(raw.data(), raw.size());
    assert(crypto::Base64Decode(b64) == raw);

    // 5. Wire RowDescription + DataRow + CommandTag parsing
    std::vector<std::uint8_t> rd;
    wire::AppendI16BE(rd, 2); // 2 cols
    // col 0: "id", typeOid = 23 (int4)
    wire::AppendCString(rd, "id");
    wire::AppendI32BE(rd, 0); wire::AppendI16BE(rd, 0); wire::AppendI32BE(rd, 23);
    wire::AppendI16BE(rd, 4); wire::AppendI32BE(rd, -1); wire::AppendI16BE(rd, 0);
    // col 1: "name", typeOid = 25 (text)
    wire::AppendCString(rd, "name");
    wire::AppendI32BE(rd, 0); wire::AppendI16BE(rd, 0); wire::AppendI32BE(rd, 25);
    wire::AppendI16BE(rd, -1); wire::AppendI32BE(rd, -1); wire::AppendI16BE(rd, 0);

    const auto fields = wire::ParseRowDescription(rd);
    assert(fields.size() == 2);
    assert(fields[0].name == "id" && fields[0].data_type_oid == 23);
    assert(fields[1].name == "name" && fields[1].data_type_oid == 25);

    std::vector<std::uint8_t> dr;
    wire::AppendI16BE(dr, 2);
    wire::AppendI32BE(dr, 2);
    dr.push_back('4'); dr.push_back('2');
    wire::AppendI32BE(dr, -1); // NULL
    const auto row = wire::ParseDataRow(dr, fields);
    assert(row.size() == 2);
    assert(!row[0].is_null && row[0].text == "42" && row[0].oid == 23);
    assert(row[1].is_null && row[1].oid == 25);

    assert(wire::ParseRowCountFromCommandTag("INSERT 0 1") == 1);
    assert(wire::ParseRowCountFromCommandTag("UPDATE 5") == 5);

    std::cout << "lamp_pg_test passed\n";
    return 0;
}
