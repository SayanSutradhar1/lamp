# Changelog

All notable changes to the **Lamp** framework are documented in this file.

## [0.6.1] - 2026-12-25

### Added
- **Native PostgreSQL (`lamp-app/db/pg`):** Zero-dependency C++20 PostgreSQL Wire Protocol v3.0 client (`runtime/db/pg_client.hpp`) and V8 bindings (`host/lamp_pg_v8.hpp`) with Trust, Cleartext, MD5, and SCRAM-SHA-256 authentication, Extended Query (`Parse`/`Bind`/`Describe`/`Execute`/`Sync`), typed OID decoding, connection pooling, and dedicated transaction clients (`Pool`, `Client`, `PoolClient`).
- **End-to-End & Unit Tests:** Added `runtime/db/tests/pg_test.cpp` (`lamp_pg_test`) and full-stack `sdk-ts/tests/pg_e2e.test.ts` verifying `lamp-app/db/pg` over `LMP1/LCB1` via `lamp_server.exe`.

### Changed
- Bumped `lamp-app`, `create-lamp-app`, and all `@sayansutradhar1/lamp-app-*` platform packages to `0.6.1`.

## [0.5.1] - 2026-12-04

### Added
- **Native MongoDB (`lamp-app/db/mongo`):** Zero-Node C++20 BSON binary codec (`runtime/db/bson.hpp`) and persistent `TCP_NODELAY` MongoDB `OP_MSG` (`opcode 2013`) connection pool (`runtime/db/mongo_client.hpp`) exposed via `host/lamp_mongo_v8.hpp` with a Mongoose-compatible `Schema`, `model`, `connect`, `disconnect`, `connection`, and `isValidObjectId` TypeScript API.
- **Compile-Time & Native V8 Sanitizer (`sanitize`):** Added `host/lamp_sanitizer.hpp` (`SanitizeV8Context`), `sdk-ts/src/sanitize.ts` (`await sanitize(fn, { parallel, reclaimMemory })`), and compile-time dependency/shim sanitization in `sdk-ts/bin/lamp.ts`.
- **Website & Docs Refresh (`web/`):** Monochrome black/white light & dark themes, Bento Grid layout, animated pure-runtime benchmark visualization, luminating Lamp SVG logo & favicon, and new docs sections for *Registry–Route Architecture (2-Layer)*, *Operation-Oriented Workflow*, *Sanitizer*, and *Native MongoDB*.

### Changed
- Bumped `lamp-app`, `create-lamp-app`, and all `@sayansutradhar1/lamp-app-*` platform packages to `0.5.1` (with `optionalDependencies` synced to `^0.5.1`).

## [0.4.2] - 2026-11-29
- Synchronized package versions across `lamp-app`, `create-lamp-app`, and platform binary packages.

## [0.4.1] - 2026-11-28
- Added `lamp build`, `lamp add <module[/sub]>`, `lamp serve --watch`, `createErrorHandler`, `log` toggle, and clean 3-file project scaffolding.
- Published `web/` documentation site and landing page.
