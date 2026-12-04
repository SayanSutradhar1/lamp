#include "db/bson.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace lamp::db::bson;

int main() {
    // 1. ObjectId generation & hex round-trip
    const auto oid1 = ObjectId::Generate();
    const auto oid2 = ObjectId::Generate();
    const std::string hex1 = oid1.ToHex();
    const std::string hex2 = oid2.ToHex();
    assert(hex1.size() == 24);
    assert(hex2.size() == 24);
    assert(hex1 != hex2);
    assert(ObjectId::IsValidHex(hex1));
    assert(!ObjectId::IsValidHex("not_an_object_id"));
    assert(!ObjectId::IsValidHex("zzzzzzzzzzzzzzzzzzzzzzzz"));

    const auto parsed = ObjectId::FromHex(hex1);
    assert(parsed.has_value());
    assert(parsed->ToHex() == hex1);

    // 2. UtcDateTime ISO-8601 formatting
    const UtcDateTime epoch0{0};
    assert(epoch0.ToIso8601() == "1970-01-01T00:00:00.000Z");

    // 3. BSON document encode & decode round-trip
    BsonDocument sub;
    sub.emplace_back("nested", BsonValue(std::int32_t{42}));

    BsonArray arr;
    arr.emplace_back(BsonValue("alpha"));
    arr.emplace_back(BsonValue(std::int64_t{9000000000LL}));
    arr.emplace_back(BsonValue(true));

    BsonDocument doc;
    doc.emplace_back("_id", BsonValue(oid1));
    doc.emplace_back("name", BsonValue("Ada Lovelace"));
    doc.emplace_back("score", BsonValue(99.5));
    doc.emplace_back("active", BsonValue(true));
    doc.emplace_back("deleted", BsonValue(nullptr));
    doc.emplace_back("createdAt", BsonValue(UtcDateTime{1700000000123LL}));
    doc.emplace_back("meta", BsonValue(std::move(sub)));
    doc.emplace_back("tags", BsonValue(std::move(arr)));

    const auto encoded = EncodeDocument(doc);
    assert(encoded.size() > 5);

    const auto decoded = DecodeDocument(encoded.data(), encoded.size());
    const BsonValue root(decoded);

    assert(root.Find("_id") && root.Find("_id")->IsObjectId());
    assert(std::get<ObjectId>(root.Find("_id")->data).ToHex() == hex1);
    assert(root.Find("name") && root.Find("name")->AsString() == "Ada Lovelace");
    assert(root.Find("score") && root.Find("score")->IsDouble());
    assert(root.Find("active") && std::get<bool>(root.Find("active")->data) == true);
    assert(root.Find("deleted") && root.Find("deleted")->IsNull());
    assert(root.Find("createdAt") && root.Find("createdAt")->IsUtcDateTime());
    assert(std::get<UtcDateTime>(root.Find("createdAt")->data).ms == 1700000000123LL);
    assert(root.Find("meta") && root.Find("meta")->Find("nested")->AsInt64() == 42);
    assert(root.Find("tags") && root.Find("tags")->IsArray());
    assert(std::get<BsonArray>(root.Find("tags")->data).size() == 3);

    std::cout << "lamp_bson_test passed\n";
    return 0;
}
