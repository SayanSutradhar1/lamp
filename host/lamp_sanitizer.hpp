#pragma once

// ============================================================
// Lamp Framework
// Host Runtime - Native V8 Context & Memory Sanitizer
//
// File: host/lamp_sanitizer.hpp
//
// Purpose:
//   1. Strips non-runnable / unused Node-environment globals
//      from the V8 execution context and reclaims heap memory.
//   2. Provides scoped `sanitize(fn, options)` execution:
//      supports in-context cleanup or parallel isolated
//      execution on `core::DynamicWorkerPool` (`V8SubtaskIsolatePool`),
//      destroying transient state immediately after work completes.
// ============================================================

#include <v8.h>

#include <array>
#include <string_view>

namespace lamp::host {

inline void SanitizeV8Context(
    ::v8::Isolate* isolate,
    ::v8::Local<::v8::Context> context,
    bool compact_heap = false
) noexcept {
    if (isolate == nullptr || context.IsEmpty()) return;

    ::v8::HandleScope handle_scope(isolate);
    ::v8::Context::Scope context_scope(context);
    auto global = context->Global();

    static constexpr std::array<std::string_view, 9> kNonRunnableNodeGlobals = {
        "require",
        "module",
        "exports",
        "__dirname",
        "__filename",
        "process",
        "Buffer",
        "global",
        "setImmediate",
    };

    for (std::string_view name : kNonRunnableNodeGlobals) {
        ::v8::Local<::v8::String> key;
        if (::v8::String::NewFromUtf8(
                isolate,
                name.data(),
                ::v8::NewStringType::kNormal,
                static_cast<int>(name.size())
            ).ToLocal(&key)) {
            bool has = false;
            if (global->HasOwnProperty(context, key).To(&has) && has) {
                (void)global->Delete(context, key);
            }
        }
    }

    if (compact_heap) {
        isolate->LowMemoryNotification();
    }
}

} // namespace lamp::host
