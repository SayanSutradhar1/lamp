#pragma once

// ============================================================
// Lamp Framework
// Host Runtime - Direct V8 <-> BSON MongoDB Bindings
//
// File: host/lamp_mongo_v8.hpp
// ============================================================

#include "db/bson.hpp"
#include "db/mongo_client.hpp"

#include <v8.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lamp::host::mongo_v8 {

inline ::v8::Local<::v8::Value> BsonToV8(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    const db::bson::BsonValue& val
) {
    if (val.IsNull()) {
        return ::v8::Null(isolate);
    }
    if (val.IsBool()) {
        return ::v8::Boolean::New(isolate, std::get<bool>(val.data));
    }
    if (val.IsInt32()) {
        return ::v8::Integer::New(isolate, std::get<std::int32_t>(val.data));
    }
    if (val.IsInt64()) {
        return ::v8::Number::New(isolate, static_cast<double>(std::get<std::int64_t>(val.data)));
    }
    if (val.IsDouble()) {
        return ::v8::Number::New(isolate, std::get<double>(val.data));
    }
    if (val.IsString()) {
        const auto& s = std::get<std::string>(val.data);
        return ::v8::String::NewFromUtf8(
            isolate,
            s.data(),
            ::v8::NewStringType::kNormal,
            static_cast<int>(s.size())
        ).ToLocalChecked();
    }
    if (val.IsObjectId()) {
        const std::string hex = std::get<db::bson::ObjectId>(val.data).ToHex();
        return ::v8::String::NewFromUtf8(
            isolate,
            hex.data(),
            ::v8::NewStringType::kNormal,
            static_cast<int>(hex.size())
        ).ToLocalChecked();
    }
    if (val.IsUtcDateTime()) {
        const auto ms = static_cast<double>(std::get<db::bson::UtcDateTime>(val.data).ms);
        ::v8::Local<::v8::Value> dt;
        if (::v8::Date::New(context, ms).ToLocal(&dt)) {
            return dt;
        }
        return ::v8::Number::New(isolate, ms);
    }
    if (val.IsArray()) {
        const auto& arr = std::get<db::bson::BsonArray>(val.data);
        auto out = ::v8::Array::New(isolate, static_cast<int>(arr.size()));
        for (std::size_t i = 0; i < arr.size(); ++i) {
            (void)out->Set(context, static_cast<std::uint32_t>(i), BsonToV8(isolate, context, arr[i]));
        }
        return out;
    }
    if (val.IsDocument()) {
        const auto& doc = std::get<db::bson::BsonDocument>(val.data);
        auto out = ::v8::Object::New(isolate);
        for (const auto& [k, v] : doc) {
            auto v8_key = ::v8::String::NewFromUtf8(
                isolate,
                k.data(),
                ::v8::NewStringType::kNormal,
                static_cast<int>(k.size())
            ).ToLocalChecked();
            (void)out->Set(context, v8_key, BsonToV8(isolate, context, v));
        }
        return out;
    }
    return ::v8::Null(isolate);
}

inline db::bson::BsonValue V8ToBson(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Value> val,
    int depth = 0
) {
    if (depth > 32 || val.IsEmpty() || val->IsNull() || val->IsUndefined()) {
        return db::bson::BsonValue(nullptr);
    }
    if (val->IsBoolean()) {
        return db::bson::BsonValue(val->BooleanValue(isolate));
    }
    if (val->IsInt32()) {
        return db::bson::BsonValue(val->Int32Value(context).FromMaybe(0));
    }
    if (val->IsNumber()) {
        const double d = val->NumberValue(context).FromMaybe(0.0);
        if (std::isfinite(d) && std::floor(d) == d &&
            d >= static_cast<double>(INT32_MIN) && d <= static_cast<double>(INT32_MAX)) {
            return db::bson::BsonValue(static_cast<std::int32_t>(d));
        }
        return db::bson::BsonValue(d);
    }
    if (val->IsDate()) {
        const double ms = val.As<::v8::Date>()->ValueOf();
        return db::bson::BsonValue(db::bson::UtcDateTime{static_cast<std::int64_t>(ms)});
    }
    if (val->IsString()) {
        ::v8::String::Utf8Value u8(isolate, val);
        return db::bson::BsonValue(std::string(*u8 ? *u8 : "", static_cast<std::size_t>(u8.length())));
    }
    if (val->IsArray()) {
        auto arr = val.As<::v8::Array>();
        const std::uint32_t len = arr->Length();
        db::bson::BsonArray out;
        out.reserve(len);
        for (std::uint32_t i = 0; i < len; ++i) {
            ::v8::Local<::v8::Value> item;
            if (arr->Get(context, i).ToLocal(&item)) {
                out.push_back(V8ToBson(isolate, context, item, depth + 1));
            }
        }
        return db::bson::BsonValue(std::move(out));
    }
    if (val->IsObject()) {
        auto obj = val.As<::v8::Object>();
        ::v8::Local<::v8::Array> keys;
        if (!obj->GetOwnPropertyNames(context).ToLocal(&keys)) {
            return db::bson::BsonValue(db::bson::BsonDocument{});
        }
        const std::uint32_t len = keys->Length();
        db::bson::BsonDocument doc;
        doc.reserve(len);
        for (std::uint32_t i = 0; i < len; ++i) {
            ::v8::Local<::v8::Value> k_val;
            if (!keys->Get(context, i).ToLocal(&k_val)) continue;
            ::v8::String::Utf8Value k_u8(isolate, k_val);
            if (!*k_u8) continue;
            ::v8::Local<::v8::Value> v_val;
            if (!obj->Get(context, k_val).ToLocal(&v_val) || v_val->IsUndefined() || v_val->IsFunction()) {
                continue;
            }
            std::string key(*k_u8, static_cast<std::size_t>(k_u8.length()));
            if (key == "_id" && v_val->IsString()) {
                ::v8::String::Utf8Value id_u8(isolate, v_val);
                if (*id_u8) {
                    if (auto oid = db::bson::ObjectId::FromHex(std::string_view(*id_u8, id_u8.length()))) {
                        doc.emplace_back(std::move(key), db::bson::BsonValue(*oid));
                        continue;
                    }
                }
            }
            doc.emplace_back(std::move(key), V8ToBson(isolate, context, v_val, depth + 1));
        }
        return db::bson::BsonValue(std::move(doc));
    }
    return db::bson::BsonValue(nullptr);
}

inline db::bson::BsonDocument V8ObjectToBsonDoc(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Value> val
) {
    auto b = V8ToBson(isolate, context, val);
    if (b.IsDocument()) {
        return std::get<db::bson::BsonDocument>(std::move(b.data));
    }
    return {};
}

inline void ResolveWithError(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Promise::Resolver> resolver,
    int code,
    const std::string& msg
) {
    auto v8_msg = ::v8::String::NewFromUtf8(
        isolate,
        msg.data(),
        ::v8::NewStringType::kNormal,
        static_cast<int>(msg.size())
    ).ToLocalChecked();
    auto err = ::v8::Exception::Error(v8_msg).As<::v8::Object>();
    if (code != 0) {
        (void)err->Set(
            context,
            ::v8::String::NewFromUtf8Literal(isolate, "code"),
            ::v8::Integer::New(isolate, code)
        );
    }
    (void)resolver->Reject(context, err);
}

inline db::mongo::MongoClient* ExtractClient(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    if (info.Data().IsEmpty()) return nullptr;
    auto data_val = info.Data().As<::v8::Value>();
    if (!data_val->IsExternal()) return nullptr;
    return static_cast<db::mongo::MongoClient*>(
        data_val.As<::v8::External>()->Value(::v8::kExternalPointerTypeTagDefault)
    );
}

inline std::string ToStdString(::v8::Isolate* isolate, ::v8::Local<::v8::Value> val) {
    ::v8::String::Utf8Value u8(isolate, val);
    return *u8 ? std::string(*u8, static_cast<std::size_t>(u8.length())) : std::string{};
}

inline void OnMongoConnect(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 1 || !info[0]->IsString()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.connect(uri) requires a URI string");
        return;
    }
    try {
        client->Connect(ToStdString(isolate, info[0]));
        (void)resolver->Resolve(context, ::v8::Undefined(isolate));
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoDisconnect(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());
    if (auto* client = ExtractClient(info)) {
        client->Disconnect();
    }
    (void)resolver->Resolve(context, ::v8::Undefined(isolate));
}

inline void OnMongoIsConnected(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto* client = ExtractClient(info);
    info.GetReturnValue().Set(::v8::Boolean::New(isolate, client && client->IsConnected()));
}

inline void OnMongoIsValidObjectId(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    if (info.Length() < 1 || !info[0]->IsString()) {
        info.GetReturnValue().Set(::v8::Boolean::New(isolate, false));
        return;
    }
    const std::string id = ToStdString(isolate, info[0]);
    info.GetReturnValue().Set(::v8::Boolean::New(isolate, db::bson::ObjectId::IsValidHex(id)));
}

inline void OnMongoInsertOne(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 2 || !info[0]->IsString() || !info[1]->IsObject()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.insertOne(collection, doc) requires (string, object)");
        return;
    }
    try {
        const std::string col = ToStdString(isolate, info[0]);
        auto doc = V8ObjectToBsonDoc(isolate, context, info[1]);
        bool has_id = false;
        for (const auto& [k, _] : doc) {
            if (k == "_id") {
                has_id = true;
                break;
            }
        }
        if (!has_id) {
            doc.emplace(doc.begin(), "_id", db::bson::BsonValue(db::bson::ObjectId::Generate()));
        }
        (void)client->InsertOne(col, doc);
        (void)resolver->Resolve(context, BsonToV8(isolate, context, db::bson::BsonValue(std::move(doc))));
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoFindById(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 2 || !info[0]->IsString() || !info[1]->IsString()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.findById(collection, id) requires (string, string)");
        return;
    }
    try {
        auto found = client->FindById(ToStdString(isolate, info[0]), ToStdString(isolate, info[1]));
        if (!found) {
            (void)resolver->Resolve(context, ::v8::Null(isolate));
        } else {
            (void)resolver->Resolve(context, BsonToV8(isolate, context, db::bson::BsonValue(std::move(*found))));
        }
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoFind(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 1 || !info[0]->IsString()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.find(collection, filter, sort, limit) invalid args");
        return;
    }
    try {
        const std::string col = ToStdString(isolate, info[0]);
        auto filter = (info.Length() >= 2 && info[1]->IsObject()) ? V8ObjectToBsonDoc(isolate, context, info[1]) : db::bson::BsonDocument{};
        auto sort = (info.Length() >= 3 && info[2]->IsObject()) ? V8ObjectToBsonDoc(isolate, context, info[2]) : db::bson::BsonDocument{};
        const std::int32_t limit = (info.Length() >= 4 && info[3]->IsNumber()) ? info[3]->Int32Value(context).FromMaybe(0) : 0;

        auto docs = client->Find(col, std::move(filter), std::move(sort), limit);
        auto arr = ::v8::Array::New(isolate, static_cast<int>(docs.size()));
        for (std::size_t i = 0; i < docs.size(); ++i) {
            (void)arr->Set(
                context,
                static_cast<std::uint32_t>(i),
                BsonToV8(isolate, context, db::bson::BsonValue(std::move(docs[i])))
            );
        }
        (void)resolver->Resolve(context, arr);
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoCountDocuments(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 1 || !info[0]->IsString()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.countDocuments(collection, filter) invalid args");
        return;
    }
    try {
        const std::string col = ToStdString(isolate, info[0]);
        auto filter = (info.Length() >= 2 && info[1]->IsObject()) ? V8ObjectToBsonDoc(isolate, context, info[1]) : db::bson::BsonDocument{};
        const std::int64_t n = client->CountDocuments(col, std::move(filter));
        (void)resolver->Resolve(context, ::v8::Number::New(isolate, static_cast<double>(n)));
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoFindByIdAndUpdate(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 3 || !info[0]->IsString() || !info[1]->IsString() || !info[2]->IsObject()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.findByIdAndUpdate(collection, id, setFields) invalid args");
        return;
    }
    try {
        const std::string col = ToStdString(isolate, info[0]);
        const std::string id = ToStdString(isolate, info[1]);
        auto fields = V8ObjectToBsonDoc(isolate, context, info[2]);
        const bool return_new = (info.Length() >= 4) ? info[3]->BooleanValue(isolate) : true;
        auto updated = client->FindByIdAndUpdate(col, id, std::move(fields), return_new);
        if (!updated) {
            (void)resolver->Resolve(context, ::v8::Null(isolate));
        } else {
            (void)resolver->Resolve(context, BsonToV8(isolate, context, db::bson::BsonValue(std::move(*updated))));
        }
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoFindByIdAndDelete(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 2 || !info[0]->IsString() || !info[1]->IsString()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.findByIdAndDelete(collection, id) invalid args");
        return;
    }
    try {
        auto deleted = client->FindByIdAndDelete(ToStdString(isolate, info[0]), ToStdString(isolate, info[1]));
        if (!deleted) {
            (void)resolver->Resolve(context, ::v8::Null(isolate));
        } else {
            (void)resolver->Resolve(context, BsonToV8(isolate, context, db::bson::BsonValue(std::move(*deleted))));
        }
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoCreateIndexes(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client || info.Length() < 2 || !info[0]->IsString() || !info[1]->IsArray()) {
        ResolveWithError(isolate, context, resolver, 0, "mongo.createIndexes(collection, specs) invalid args");
        return;
    }
    try {
        const std::string col = ToStdString(isolate, info[0]);
        auto arr_val = V8ToBson(isolate, context, info[1]);
        if (arr_val.IsArray()) {
            client->CreateIndexes(col, std::get<db::bson::BsonArray>(std::move(arr_val.data)));
        }
        (void)resolver->Resolve(context, ::v8::Undefined(isolate));
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void OnMongoDropDatabase(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* client = ExtractClient(info);
    if (!client) {
        ResolveWithError(isolate, context, resolver, 0, "mongo client unavailable");
        return;
    }
    try {
        if (client->IsConnected()) {
            client->DropDatabase();
        }
        (void)resolver->Resolve(context, ::v8::Undefined(isolate));
    } catch (const db::mongo::MongoError& ex) {
        ResolveWithError(isolate, context, resolver, ex.code, ex.what());
    } catch (const std::exception& ex) {
        ResolveWithError(isolate, context, resolver, 0, ex.what());
    }
}

inline void InstallMongoBindings(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    db::mongo::MongoClient* client
) {
    auto ext = ::v8::External::New(isolate, client, ::v8::kExternalPointerTypeTagDefault);
    auto mongo_obj = ::v8::Object::New(isolate);

    auto bind = [&](const char* name, ::v8::FunctionCallback cb) {
        ::v8::Local<::v8::Function> fn;
        if (::v8::Function::New(context, cb, ext).ToLocal(&fn)) {
            auto key = ::v8::String::NewFromUtf8(isolate, name, ::v8::NewStringType::kNormal).ToLocalChecked();
            (void)mongo_obj->Set(context, key, fn);
        }
    };

    bind("connect", &OnMongoConnect);
    bind("disconnect", &OnMongoDisconnect);
    bind("isConnected", &OnMongoIsConnected);
    bind("isValidObjectId", &OnMongoIsValidObjectId);
    bind("insertOne", &OnMongoInsertOne);
    bind("findById", &OnMongoFindById);
    bind("find", &OnMongoFind);
    bind("countDocuments", &OnMongoCountDocuments);
    bind("findByIdAndUpdate", &OnMongoFindByIdAndUpdate);
    bind("findByIdAndDelete", &OnMongoFindByIdAndDelete);
    bind("createIndexes", &OnMongoCreateIndexes);
    bind("dropDatabase", &OnMongoDropDatabase);

    ::v8::Local<::v8::Value> lamp_val;
    if (context->Global()->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "Lamp")).ToLocal(&lamp_val) &&
        lamp_val->IsObject()) {
        (void)lamp_val.As<::v8::Object>()->Set(
            context,
            ::v8::String::NewFromUtf8Literal(isolate, "mongo"),
            mongo_obj
        );
    }
}

} // namespace lamp::host::mongo_v8
