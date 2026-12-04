# Changelog

All notable changes to the **Lamp** framework are documented in this file.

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
