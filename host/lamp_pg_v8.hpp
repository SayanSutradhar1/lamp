#pragma once

// ============================================================
// Lamp Framework
// Host Runtime - Direct V8 <-> PostgreSQL v3 Bindings
//
// File: host/lamp_pg_v8.hpp
// ============================================================

#include "db/pg_client.hpp"

#include <v8.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace lamp::host::pg_v8 {

inline std::string ToStdString(::v8::Isolate* isolate, ::v8::Local<::v8::Value> val) {
    ::v8::String::Utf8Value u8(isolate, val);
    return *u8 ? std::string(*u8, static_cast<std::size_t>(u8.length())) : std::string{};
}

inline db::pg::PgRegistry* ExtractRegistry(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    if (info.Data().IsEmpty()) return nullptr;
    auto data_val = info.Data().As<::v8::Value>();
    if (!data_val->IsExternal()) return nullptr;
    return static_cast<db::pg::PgRegistry*>(
        data_val.As<::v8::External>()->Value(::v8::kExternalPointerTypeTagDefault)
    );
}

inline void RejectPgError(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Promise::Resolver> resolver,
    const db::pg::PgError& ex
) {
    auto v8_msg = ::v8::String::NewFromUtf8(
        isolate, ex.what(), ::v8::NewStringType::kNormal
    ).ToLocalChecked();
    auto err = ::v8::Exception::Error(v8_msg).As<::v8::Object>();
    auto set_str = [&](const char* key, const std::string& val) {
        if (val.empty()) return;
        (void)err->Set(
            context,
            ::v8::String::NewFromUtf8(isolate, key, ::v8::NewStringType::kNormal).ToLocalChecked(),
            ::v8::String::NewFromUtf8(isolate, val.data(), ::v8::NewStringType::kNormal, static_cast<int>(val.size())).ToLocalChecked()
        );
    };
    set_str("code", ex.code);
    set_str("severity", ex.severity);
    set_str("detail", ex.detail);
    set_str("constraint", ex.constraint);
    (void)resolver->Reject(context, err);
}

inline void RejectStdError(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Promise::Resolver> resolver,
    const std::string& msg
) {
    auto v8_msg = ::v8::String::NewFromUtf8(
        isolate, msg.data(), ::v8::NewStringType::kNormal, static_cast<int>(msg.size())
    ).ToLocalChecked();
    (void)resolver->Reject(context, ::v8::Exception::Error(v8_msg));
}

inline ::v8::Local<::v8::Value> CellToV8(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    const db::pg::PgCell& cell
) {
    if (cell.is_null) return ::v8::Null(isolate);
    switch (cell.oid) {
        case 16: // bool
            return ::v8::Boolean::New(isolate, cell.text == "t" || cell.text == "true");
        case 21: // int2
        case 23: // int4
            return ::v8::Integer::New(isolate, static_cast<std::int32_t>(std::strtol(cell.text.c_str(), nullptr, 10)));
        case 20: // int8
        case 700: // float4
        case 701: // float8
        case 1700: // numeric
            return ::v8::Number::New(isolate, std::strtod(cell.text.c_str(), nullptr));
        case 114: // json
        case 3802: { // jsonb
            auto v8_str = ::v8::String::NewFromUtf8(
                isolate, cell.text.data(), ::v8::NewStringType::kNormal, static_cast<int>(cell.text.size())
            ).ToLocalChecked();
            ::v8::Local<::v8::Value> parsed;
            if (::v8::JSON::Parse(context, v8_str).ToLocal(&parsed)) {
                return parsed;
            }
            return v8_str;
        }
        default:
            return ::v8::String::NewFromUtf8(
                isolate, cell.text.data(), ::v8::NewStringType::kNormal, static_cast<int>(cell.text.size())
            ).ToLocalChecked();
    }
}

inline ::v8::Local<::v8::Object> ResultToV8(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    const db::pg::PgQueryResult& res
) {
    auto out = ::v8::Object::New(isolate);

    auto rows_arr = ::v8::Array::New(isolate, static_cast<int>(res.rows.size()));
    std::vector<::v8::Local<::v8::String>> col_keys;
    col_keys.reserve(res.fields.size());
    for (const auto& f : res.fields) {
        col_keys.push_back(::v8::String::NewFromUtf8(
            isolate, f.name.data(), ::v8::NewStringType::kNormal, static_cast<int>(f.name.size())
        ).ToLocalChecked());
    }

    for (std::size_t r = 0; r < res.rows.size(); ++r) {
        auto row_obj = ::v8::Object::New(isolate);
        const auto& row = res.rows[r];
        for (std::size_t c = 0; c < row.size() && c < col_keys.size(); ++c) {
            (void)row_obj->Set(context, col_keys[c], CellToV8(isolate, context, row[c]));
        }
        (void)rows_arr->Set(context, static_cast<std::uint32_t>(r), row_obj);
    }

    auto fields_arr = ::v8::Array::New(isolate, static_cast<int>(res.fields.size()));
    for (std::size_t i = 0; i < res.fields.size(); ++i) {
        auto f_obj = ::v8::Object::New(isolate);
        (void)f_obj->Set(context, ::v8::String::NewFromUtf8Literal(isolate, "name"), col_keys[i]);
        (void)f_obj->Set(
            context,
            ::v8::String::NewFromUtf8Literal(isolate, "dataTypeID"),
            ::v8::Number::New(isolate, static_cast<double>(res.fields[i].data_type_oid))
        );
        (void)fields_arr->Set(context, static_cast<std::uint32_t>(i), f_obj);
    }

    (void)out->Set(context, ::v8::String::NewFromUtf8Literal(isolate, "rows"), rows_arr);
    (void)out->Set(
        context,
        ::v8::String::NewFromUtf8Literal(isolate, "rowCount"),
        ::v8::Number::New(isolate, static_cast<double>(res.row_count))
    );
    (void)out->Set(
        context,
        ::v8::String::NewFromUtf8Literal(isolate, "command"),
        ::v8::String::NewFromUtf8(
            isolate, res.command.data(), ::v8::NewStringType::kNormal, static_cast<int>(res.command.size())
        ).ToLocalChecked()
    );
    (void)out->Set(context, ::v8::String::NewFromUtf8Literal(isolate, "fields"), fields_arr);
    return out;
}

inline std::vector<db::pg::PgParam> ExtractParams(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    ::v8::Local<::v8::Value> val
) {
    std::vector<db::pg::PgParam> params;
    if (val.IsEmpty() || !val->IsArray()) return params;
    auto arr = val.As<::v8::Array>();
    const std::uint32_t len = arr->Length();
    params.reserve(len);
    for (std::uint32_t i = 0; i < len; ++i) {
        ::v8::Local<::v8::Value> item;
        if (!arr->Get(context, i).ToLocal(&item) || item->IsNull() || item->IsUndefined()) {
            params.push_back(db::pg::PgParam::Null());
        } else if (item->IsBoolean()) {
            params.push_back(db::pg::PgParam::Text(item->BooleanValue(isolate) ? "true" : "false"));
        } else if (item->IsDate()) {
            ::v8::Local<::v8::Value> iso;
            auto date_obj = item.As<::v8::Date>();
            ::v8::Local<::v8::Value> to_iso_val;
            if (date_obj->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "toISOString")).ToLocal(&to_iso_val) &&
                to_iso_val->IsFunction() &&
                to_iso_val.As<::v8::Function>()->Call(context, date_obj, 0, nullptr).ToLocal(&iso)) {
                params.push_back(db::pg::PgParam::Text(ToStdString(isolate, iso)));
            } else {
                params.push_back(db::pg::PgParam::Text(ToStdString(isolate, item)));
            }
        } else if (item->IsObject() && !item->IsArrayBufferView()) {
            ::v8::Local<::v8::String> json_str;
            if (::v8::JSON::Stringify(context, item).ToLocal(&json_str)) {
                params.push_back(db::pg::PgParam::Text(ToStdString(isolate, json_str)));
            } else {
                params.push_back(db::pg::PgParam::Text(ToStdString(isolate, item)));
            }
        } else {
            params.push_back(db::pg::PgParam::Text(ToStdString(isolate, item)));
        }
    }
    return params;
}

inline void OnPgCreatePool(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto* reg = ExtractRegistry(info);
    if (!reg) {
        isolate->ThrowError("pg registry unavailable");
        return;
    }

    db::pg::PgConnectConfig cfg;
    if (info.Length() >= 1 && info[0]->IsString()) {
        cfg = db::pg::PgConnectConfig::ParseUri(ToStdString(isolate, info[0]));
    } else if (info.Length() >= 1 && info[0]->IsObject()) {
        auto obj = info[0].As<::v8::Object>();
        auto get_str = [&](const char* key, std::string& target) {
            ::v8::Local<::v8::Value> v;
            if (obj->Get(context, ::v8::String::NewFromUtf8(isolate, key, ::v8::NewStringType::kNormal).ToLocalChecked()).ToLocal(&v) &&
                v->IsString()) {
                target = ToStdString(isolate, v);
            }
        };
        ::v8::Local<::v8::Value> cs_val;
        if (obj->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "connectionString")).ToLocal(&cs_val) &&
            cs_val->IsString()) {
            cfg = db::pg::PgConnectConfig::ParseUri(ToStdString(isolate, cs_val));
        }
        get_str("host", cfg.host);
        get_str("user", cfg.user);
        get_str("password", cfg.password);
        get_str("database", cfg.database);
        ::v8::Local<::v8::Value> port_val;
        if (obj->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "port")).ToLocal(&port_val) &&
            port_val->IsNumber()) {
            cfg.port = static_cast<std::uint16_t>(port_val->Int32Value(context).FromMaybe(5432));
        }
        ::v8::Local<::v8::Value> max_val;
        if (obj->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "max")).ToLocal(&max_val) &&
            max_val->IsNumber()) {
            const auto m = max_val->Int32Value(context).FromMaybe(10);
            if (m > 0) cfg.max_pool_size = static_cast<std::size_t>(m);
        }
    }

    const std::uint64_t id = reg->CreatePool(std::move(cfg));
    info.GetReturnValue().Set(::v8::Number::New(isolate, static_cast<double>(id)));
}

inline void OnPgQuery(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* reg = ExtractRegistry(info);
    if (!reg || info.Length() < 2 || !info[0]->IsNumber() || !info[1]->IsString()) {
        RejectStdError(isolate, context, resolver, "pg.query(poolId, sql, params) invalid arguments");
        return;
    }

    try {
        const std::uint64_t pool_id = static_cast<std::uint64_t>(info[0]->NumberValue(context).FromMaybe(0));
        auto pool = reg->GetPool(pool_id);
        if (!pool) {
            RejectStdError(isolate, context, resolver, "PostgreSQL pool not found or closed");
            return;
        }
        const std::string sql = ToStdString(isolate, info[1]);
        const auto params = (info.Length() >= 3) ? ExtractParams(isolate, context, info[2]) : std::vector<db::pg::PgParam>{};
        const auto res = pool->Query(sql, params);
        (void)resolver->Resolve(context, ResultToV8(isolate, context, res));
    } catch (const db::pg::PgError& ex) {
        RejectPgError(isolate, context, resolver, ex);
    } catch (const std::exception& ex) {
        RejectStdError(isolate, context, resolver, ex.what());
    }
}

inline void OnPgAcquireClient(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* reg = ExtractRegistry(info);
    if (!reg || info.Length() < 1 || !info[0]->IsNumber()) {
        RejectStdError(isolate, context, resolver, "pg.acquireClient(poolId) invalid arguments");
        return;
    }
    try {
        const std::uint64_t pool_id = static_cast<std::uint64_t>(info[0]->NumberValue(context).FromMaybe(0));
        const std::uint64_t cid = reg->AcquireClient(pool_id);
        (void)resolver->Resolve(context, ::v8::Number::New(isolate, static_cast<double>(cid)));
    } catch (const db::pg::PgError& ex) {
        RejectPgError(isolate, context, resolver, ex);
    } catch (const std::exception& ex) {
        RejectStdError(isolate, context, resolver, ex.what());
    }
}

inline void OnPgClientQuery(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* reg = ExtractRegistry(info);
    if (!reg || info.Length() < 2 || !info[0]->IsNumber() || !info[1]->IsString()) {
        RejectStdError(isolate, context, resolver, "pg.clientQuery(clientId, sql, params) invalid arguments");
        return;
    }
    try {
        const std::uint64_t cid = static_cast<std::uint64_t>(info[0]->NumberValue(context).FromMaybe(0));
        const std::string sql = ToStdString(isolate, info[1]);
        const auto params = (info.Length() >= 3) ? ExtractParams(isolate, context, info[2]) : std::vector<db::pg::PgParam>{};
        const auto res = reg->ClientQuery(cid, sql, params);
        (void)resolver->Resolve(context, ResultToV8(isolate, context, res));
    } catch (const db::pg::PgError& ex) {
        RejectPgError(isolate, context, resolver, ex);
    } catch (const std::exception& ex) {
        RejectStdError(isolate, context, resolver, ex.what());
    }
}

inline void OnPgReleaseClient(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto* reg = ExtractRegistry(info);
    if (!reg || info.Length() < 1 || !info[0]->IsNumber()) return;
    const std::uint64_t cid = static_cast<std::uint64_t>(info[0]->NumberValue(context).FromMaybe(0));
    reg->ReleaseClient(cid);
}

inline void OnPgEndPool(const ::v8::FunctionCallbackInfo<::v8::Value>& info) {
    auto* isolate = info.GetIsolate();
    auto context = isolate->GetCurrentContext();
    auto resolver = ::v8::Promise::Resolver::New(context).ToLocalChecked();
    info.GetReturnValue().Set(resolver->GetPromise());

    auto* reg = ExtractRegistry(info);
    if (reg && info.Length() >= 1 && info[0]->IsNumber()) {
        const std::uint64_t pool_id = static_cast<std::uint64_t>(info[0]->NumberValue(context).FromMaybe(0));
        reg->EndPool(pool_id);
    }
    (void)resolver->Resolve(context, ::v8::Undefined(isolate));
}

inline void InstallPgBindings(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    db::pg::PgRegistry* reg
) {
    auto ext = ::v8::External::New(isolate, reg, ::v8::kExternalPointerTypeTagDefault);
    auto pg_obj = ::v8::Object::New(isolate);

    auto bind = [&](const char* name, ::v8::FunctionCallback cb) {
        ::v8::Local<::v8::Function> fn;
        if (::v8::Function::New(context, cb, ext).ToLocal(&fn)) {
            auto key = ::v8::String::NewFromUtf8(isolate, name, ::v8::NewStringType::kNormal).ToLocalChecked();
            (void)pg_obj->Set(context, key, fn);
        }
    };

    bind("createPool", &OnPgCreatePool);
    bind("query", &OnPgQuery);
    bind("acquireClient", &OnPgAcquireClient);
    bind("clientQuery", &OnPgClientQuery);
    bind("releaseClient", &OnPgReleaseClient);
    bind("endPool", &OnPgEndPool);

    ::v8::Local<::v8::Value> lamp_val;
    if (context->Global()->Get(context, ::v8::String::NewFromUtf8Literal(isolate, "Lamp")).ToLocal(&lamp_val) &&
        lamp_val->IsObject()) {
        (void)lamp_val.As<::v8::Object>()->Set(
            context,
            ::v8::String::NewFromUtf8Literal(isolate, "pg"),
            pg_obj
        );
    }
}

} // namespace lamp::host::pg_v8
