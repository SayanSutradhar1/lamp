import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import test from "node:test";
import { bundleEntryForEmbeddedV8, resolveLampServerBinary } from "../bin/lamp.ts";
import { createLampClient, isLampClientError } from "../../client-ts/dist/src/index.js";

function encodePgMsg(type: string, body: Buffer): Buffer {
  const out = Buffer.allocUnsafe(5 + body.length);
  out.writeUInt8(type.charCodeAt(0), 0);
  out.writeInt32BE(4 + body.length, 1);
  body.copy(out, 5);
  return out;
}

function encodeRowDescription(cols: Array<{ name: string; oid: number }>): Buffer {
  const parts: Buffer[] = [Buffer.alloc(2)];
  parts[0].writeInt16BE(cols.length, 0);
  for (const col of cols) {
    const nameBuf = Buffer.from(col.name + "\0", "utf8");
    const meta = Buffer.alloc(18);
    meta.writeInt32BE(0, 0); // tableOid
    meta.writeInt16BE(0, 4); // attrNum
    meta.writeUInt32BE(col.oid, 6); // typeOid
    meta.writeInt16BE(-1, 10);
    meta.writeInt32BE(-1, 12);
    meta.writeInt16BE(0, 16);
    parts.push(nameBuf, meta);
  }
  return encodePgMsg("T", Buffer.concat(parts));
}

function encodeDataRow(vals: Array<string | null>): Buffer {
  const parts: Buffer[] = [Buffer.alloc(2)];
  parts[0].writeInt16BE(vals.length, 0);
  for (const v of vals) {
    if (v === null) {
      const len = Buffer.alloc(4);
      len.writeInt32BE(-1, 0);
      parts.push(len);
    } else {
      const data = Buffer.from(v, "utf8");
      const len = Buffer.alloc(4);
      len.writeInt32BE(data.length, 0);
      parts.push(len, data);
    }
  }
  return encodePgMsg("D", Buffer.concat(parts));
}

function encodeCommandComplete(tag: string): Buffer {
  return encodePgMsg("C", Buffer.from(tag + "\0", "utf8"));
}

function encodeReadyForQuery(): Buffer {
  return encodePgMsg("Z", Buffer.from("I", "ascii"));
}

function encodeErrorResponse(code: string, message: string): Buffer {
  const buf = Buffer.concat([
    Buffer.from("SERROR\0", "utf8"),
    Buffer.from(`C${code}\0`, "utf8"),
    Buffer.from(`M${message}\0`, "utf8"),
    Buffer.from([0]),
  ]);
  return encodePgMsg("E", buf);
}

async function getFreePort(): Promise<number> {
  return new Promise((resolve, reject) => {
    const s = net.createServer();
    s.listen(0, "127.0.0.1", () => {
      const port = (s.address() as net.AddressInfo).port;
      s.close(() => resolve(port));
    });
    s.on("error", reject);
  });
}

test("end-to-end lamp-app/db/pg over LMP1/LCB1 via lamp_server.exe", async () => {
  const rows: Array<{ id: number; name: string; email: string; active: boolean; meta: Record<string, unknown> }> = [];
  let nextId = 1;
  const salt = Buffer.from([0x11, 0x22, 0x33, 0x44]);
  const expectedInner = createHash("md5").update("secretpostgres").digest("hex");
  const expectedMd5 = "md5" + createHash("md5").update(Buffer.concat([Buffer.from(expectedInner), salt])).digest("hex");

  // Minimal PostgreSQL v3.0 wire server with MD5 auth + Extended Query support
  const pgServer = net.createServer((sock) => {
    sock.on("error", () => {});
    let buf: Buffer = Buffer.alloc(0);
    let authed = false;
    let currentSql = "";
    let currentParams: Array<string | null> = [];

    sock.on("data", (chunk: Buffer) => {
      buf = Buffer.concat([buf, chunk]);
      while (buf.length >= 4) {
        if (!authed) {
          const len = buf.readInt32BE(0);
          if (buf.length < len) break;
          buf = buf.subarray(len);
          // Send AuthenticationMD5Password (type 'R', auth=5 + 4B salt)
          const authBody = Buffer.alloc(8);
          authBody.writeInt32BE(5, 0);
          salt.copy(authBody, 4);
          sock.write(encodePgMsg("R", authBody));
          authed = true;
          continue;
        }
        if (buf.length < 5) break;
        const msgType = String.fromCharCode(buf[0]);
        const len = buf.readInt32BE(1);
        if (buf.length < 1 + len) break;
        const body = buf.subarray(5, 1 + len);
        buf = buf.subarray(1 + len);

        if (msgType === "p") {
          const pw = body.subarray(0, body.length - 1).toString("utf8");
          if (pw !== expectedMd5) {
            sock.write(encodeErrorResponse("28P01", "password authentication failed"));
            sock.end();
            return;
          }
          const okBody = Buffer.alloc(4);
          okBody.writeInt32BE(0, 0);
          sock.write(Buffer.concat([encodePgMsg("R", okBody), encodeReadyForQuery()]));
        } else if (msgType === "P") {
          const firstNul = body.indexOf(0);
          const secondNul = body.indexOf(0, firstNul + 1);
          currentSql = body.subarray(firstNul + 1, secondNul).toString("utf8");
          sock.write(encodePgMsg("1", Buffer.alloc(0)));
        } else if (msgType === "B") {
          let off = body.indexOf(0) + 1; // skip portal
          off = body.indexOf(0, off) + 1; // skip stmt
          const fmtCount = body.readInt16BE(off);
          off += 2 + fmtCount * 2;
          const pCount = body.readInt16BE(off);
          off += 2;
          currentParams = [];
          for (let i = 0; i < pCount; i += 1) {
            const pLen = body.readInt32BE(off);
            off += 4;
            if (pLen < 0) {
              currentParams.push(null);
            } else {
              currentParams.push(body.subarray(off, off + pLen).toString("utf8"));
              off += pLen;
            }
          }
          sock.write(encodePgMsg("2", Buffer.alloc(0)));
        } else if (msgType === "D") {
          // Described on Execute for simplicity
        } else if (msgType === "E") {
          if (currentSql.startsWith("INSERT INTO users")) {
            const [name, email, activeStr, metaStr] = currentParams;
            if (rows.some((r) => r.email === email)) {
              sock.write(encodeErrorResponse("23505", `duplicate key value violates unique constraint "users_email_key"`));
            } else {
              const row = {
                id: nextId++,
                name: name ?? "",
                email: email ?? "",
                active: activeStr === "true",
                meta: metaStr ? (JSON.parse(metaStr) as Record<string, unknown>) : {},
              };
              rows.push(row);
              sock.write(
                Buffer.concat([
                  encodeRowDescription([
                    { name: "id", oid: 23 },
                    { name: "name", oid: 25 },
                    { name: "email", oid: 25 },
                    { name: "active", oid: 16 },
                    { name: "meta", oid: 3802 },
                  ]),
                  encodeDataRow([
                    String(row.id),
                    row.name,
                    row.email,
                    row.active ? "t" : "f",
                    JSON.stringify(row.meta),
                  ]),
                  encodeCommandComplete("INSERT 0 1"),
                ])
              );
            }
          } else if (currentSql.startsWith("SELECT")) {
            const out: Buffer[] = [
              encodeRowDescription([
                { name: "id", oid: 23 },
                { name: "name", oid: 25 },
                { name: "email", oid: 25 },
                { name: "active", oid: 16 },
                { name: "meta", oid: 3802 },
              ]),
            ];
            for (const row of rows) {
              out.push(
                encodeDataRow([
                  String(row.id),
                  row.name,
                  row.email,
                  row.active ? "t" : "f",
                  JSON.stringify(row.meta),
                ])
              );
            }
            out.push(encodeCommandComplete(`SELECT ${rows.length}`));
            sock.write(Buffer.concat(out));
          } else if (currentSql === "BEGIN" || currentSql === "COMMIT") {
            sock.write(encodeCommandComplete(currentSql));
          } else if (currentSql.startsWith("UPDATE users")) {
            const [newName, idStr] = currentParams;
            const found = rows.find((r) => r.id === Number(idStr));
            if (found && newName) found.name = newName;
            sock.write(encodeCommandComplete(`UPDATE ${found ? 1 : 0}`));
          }
        } else if (msgType === "S") {
          sock.write(encodeReadyForQuery());
        } else if (msgType === "X") {
          sock.end();
        }
      }
    });
  });

  await new Promise<void>((resolve) => pgServer.listen(0, "127.0.0.1", () => resolve()));
  const pgPort = (pgServer.address() as net.AddressInfo).port;

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "lamp-pg-e2e-"));
  const entryTsPath = path.join(tmpDir, "app.ts");
  const compiledPath = path.join(tmpDir, "app.v8.js");

  fs.writeFileSync(
    entryTsPath,
    `
import { LampError, createLampApp, createLampRegistry, createLampRouter, s } from "lamp-app";
import { Pool } from "lamp-app/db/pg";

const pool = new Pool("postgresql://postgres:secret@127.0.0.1:${pgPort}/lamp_e2e");

const usersRegistry = createLampRegistry()
  .add("create", {
    input: s.object({
      name: s.string({ minLength: 1 }),
      email: s.string({ minLength: 3 }),
      active: s.boolean(),
      meta: s.object({ tier: s.string() }),
    }),
    output: s.object({
      id: s.number(),
      name: s.string(),
      email: s.string(),
      active: s.boolean(),
      meta: s.object({ tier: s.string() }),
    }),
    handler: async ({ input }) => {
      try {
        const res = await pool.query<{
          id: number;
          name: string;
          email: string;
          active: boolean;
          meta: { tier: string };
        }>(
          "INSERT INTO users (name, email, active, meta) VALUES ($1, $2, $3, $4) RETURNING id, name, email, active, meta",
          [input.name, input.email, input.active, input.meta]
        );
        return res.rows[0];
      } catch (err: any) {
        if (err && err.code === "23505") {
          throw new LampError("Duplicate email", {
            code: "ALREADY_EXISTS",
            identifier: "PG_UNIQUE_VIOLATION",
          });
        }
        throw err;
      }
    },
  })
  .add("list", {
    output: s.object({
      rows: s.array(s.object({
        id: s.number(),
        name: s.string(),
        email: s.string(),
        active: s.boolean(),
        meta: s.object({ tier: s.string() }),
      })),
      rowCount: s.number(),
    }),
    handler: async () => {
      const res = await pool.query("SELECT id, name, email, active, meta FROM users");
      return { rows: res.rows, rowCount: res.rowCount };
    },
  })
  .add("txRename", {
    input: s.object({ id: s.number(), name: s.string() }),
    output: s.object({ updated: s.number() }),
    handler: async ({ input }) => {
      const client = await pool.connect();
      try {
        await client.query("BEGIN");
        const r = await client.query("UPDATE users SET name = $1 WHERE id = $2", [input.name, input.id]);
        await client.query("COMMIT");
        return { updated: r.rowCount };
      } finally {
        client.release();
      }
    },
  });

const rootRouter = createLampRouter({
  target: "app",
  nesting: [createLampRouter({ target: "users", registry: [usersRegistry] })],
});

const app = createLampApp({ log: false });
app.onStop(async () => {
  await pool.end();
});
app.registerRouter(rootRouter);
await app.start();
`,
    "utf8"
  );

  const bundled = bundleEntryForEmbeddedV8(entryTsPath);
  fs.writeFileSync(compiledPath, bundled, "utf8");

  const lampPort = await getFreePort();
  const bin = resolveLampServerBinary();
  const proc = spawn(
    bin,
    ["--entry", compiledPath, "--host", "127.0.0.1", "--port", String(lampPort)],
    { stdio: ["ignore", "pipe", "pipe"] }
  );
  let stdout = "";
  let stderr = "";
  proc.stdout?.on("data", (d: Buffer) => {
    stdout += d.toString();
  });
  proc.stderr?.on("data", (d: Buffer) => {
    stderr += d.toString();
  });

  const client = createLampClient({ url: `lmp://127.0.0.1:${lampPort}`, timeoutMs: 5000 });
  try {
    const deadline = Date.now() + 8000;
    while (Date.now() < deadline) {
      if (proc.exitCode !== null) {
        throw new Error(`lamp_server exited early (${proc.exitCode}). Stderr: ${stderr}`);
      }
      try {
        await client.ping();
        break;
      } catch {
        await new Promise((r) => setTimeout(r, 50));
      }
    }

    // 1. Insert with typed int4, bool, jsonb OID decoding
    const created = await client.call<{
      id: number;
      name: string;
      email: string;
      active: boolean;
      meta: { tier: string };
    }>("app.users.create", {
      name: "Ada Lovelace",
      email: "ada@lamp.dev",
      active: true,
      meta: { tier: "pro" },
    });
    assert.equal(created.id, 1);
    assert.equal(created.active, true);
    assert.equal(created.meta.tier, "pro");

    // 2. Duplicate key error propagation (SQLSTATE 23505)
    await assert.rejects(
      () =>
        client.call("app.users.create", {
          name: "Ada Clone",
          email: "ada@lamp.dev",
          active: false,
          meta: { tier: "free" },
        }),
      (err: unknown) => isLampClientError(err) && err.code === "ALREADY_EXISTS"
    );

    // 3. Dedicated transaction client (pool.connect -> BEGIN -> UPDATE -> COMMIT -> release)
    const txRes = await client.call<{ updated: number }>("app.users.txRename", {
      id: 1,
      name: "Ada Byron",
    });
    assert.equal(txRes.updated, 1);

    // 4. List rows & verify updated state
    const listed = await client.call<{ rows: Array<{ id: number; name: string }>; rowCount: number }>(
      "app.users.list",
      {}
    );
    assert.equal(listed.rowCount, 1);
    assert.equal(listed.rows[0].name, "Ada Byron");
  } finally {
    await client.close();
    proc.kill("SIGTERM");
    await new Promise<void>((resolve) => proc.once("exit", () => resolve()));
    pgServer.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
