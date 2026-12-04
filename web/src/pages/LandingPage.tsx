import {
  ArrowRight,
  BookOpen,
  Check,
  Copy,
  Cpu,
  Database,
  FileCode2,
  Gauge,
  Layers,
  Lock,
  Network,
  RotateCcw,
  ShieldCheck,
  Terminal,
  Zap,
} from "lucide-react";
import { useEffect, useRef, useState } from "react";
import { Link } from "react-router-dom";
import { CodeBlock } from "../components/CodeBlock";
import { GitHubIcon } from "../components/GitHubIcon";
import { LampLogo } from "../components/LampLogo";
import { ThemeSwitcher } from "../components/ThemeSwitcher";
import { GITHUB_URL } from "../data/docsData";

const CODE_TABS = [
  {
    id: "routing",
    label: "Two-Layer Routing",
    filename: "src/modules/users/users.router.ts",
    code: `import { createLampRegistry, createLampRouter, createErrorHandler, s } from "lamp-app";
import { localUsersRouter } from "./local_users/local_users.router.ts";

const usersRegistry = createLampRegistry({
  onError: createErrorHandler({ log: true }),
}).add("get", {
  input: s.object({ id: s.string({ minLength: 1 }) }),
  output: s.object({ id: s.string(), name: s.string() }),
  cache: { ttl: 60 },
  handler: ({ input }) => ({ id: input.id, name: "Ada Lovelace" }),
});

// Resolves to "app.users.get" and "app.users.local_users.*"
export const usersRouter = createLampRouter({
  description: "Users route module",
  target: "users",
  registry: [usersRegistry],
  nesting: [localUsersRouter],
});`,
  },
  {
    id: "parallel",
    label: "C++ Parallelism & Files",
    filename: "src/modules/compute/compute.registry.ts",
    code: `import { createLampRegistry, s } from "lamp-app";

export const computeRegistry = createLampRegistry()
  .add("parallel", {
    input: s.object({ items: s.array(s.number()) }),
    output: s.object({ results: s.array(s.number()) }),
    handler: async ({ input, ctx }) => ({
      results: await ctx.parallel(input.items, (n) => (n * 2654435761) >>> 0),
    }),
  })
  .add("upload", {
    input: s.object({ file: s.file({ maxSizeBytes: 5 * 1024 * 1024 }) }),
    output: s.object({ name: s.string(), bytes: s.number() }),
    handler: ({ input }) => ({
      name: input.file.name,
      bytes: input.file.data.byteLength,
    }),
  });`,
  },
  {
    id: "bootstrap",
    label: "App & Origin Policy",
    filename: "src/app.ts",
    code: `import { createLampApp } from "lamp-app";
import { rootRouter } from "./router.ts";

const app = createLampApp({
  transport: "lmp1-binary",
  serialization: "lcb1",
  execution: "parallel-dynamic",
  log: true,
  cache: { enabled: true, defaultTtl: 60, maxTtlLimitSeconds: 300 },
  allowOrigin: (expose, callback) => {
    expose(["http://localhost:5173"]);
    callback();
    return true;
  },
});

app.registerRouter(rootRouter);
await app.start();`,
  },
  {
    id: "mongo",
    label: "Native Mongo & Sanitize",
    filename: "src/modules/users/users.registry.ts",
    code: `import { createLampRegistry, sanitize, s } from "lamp-app";
import mongoose, { Schema, model } from "lamp-app/db/mongo";

const UserModel = model("User", new Schema({
  name: { type: String, required: true, trim: true },
  email: { type: String, required: true, unique: true, lowercase: true },
}, { timestamps: true }));

export const usersRegistry = createLampRegistry()
  .add("init", {
    output: s.object({ connected: s.boolean() }),
    handler: async () => await sanitize(async () => {
      await mongoose.connect("mongodb://127.0.0.1:27017/app");
      await UserModel.syncIndexes();
      return { connected: true };
    }, { reclaimMemory: true }),
  });`,
  },
  {
    id: "client",
    label: "Node & Browser Client",
    filename: "client.ts",
    code: `import { createLampClient } from "lamp-client/browser";

const client = createLampClient({ url: "ws://127.0.0.1:3000" });

const manifest = await client.manifest();
const { data, meta } = await client.callWithMeta("app.users.get", { id: "u_1" });
console.log(data, { cacheHit: meta.cacheHit, responseBytes: meta.responseBytes });`,
  },
] as const;

interface BenchmarkMetric {
  readonly label: string;
  readonly expressLabel: string;
  readonly lampLabel: string;
  readonly expressPct: number;
  readonly lampPct: number;
  readonly badge: string;
  readonly note: string;
}

const PURE_RUNTIME_METRICS: readonly BenchmarkMetric[] = [
  {
    label: "Pure Runtime Throughput (750 ops/run)",
    expressLabel: "Express.js: 3,253.0 RPS (0.291 ms)",
    lampLabel: "C++ Lamp: 4,822.4 RPS (0.207 ms)",
    expressPct: 67,
    lampPct: 100,
    badge: "1.41x faster",
    note: "Higher RPS is better",
  },
  {
    label: "Wire Bandwidth (200 ops/run)",
    expressLabel: "Express JSON: 97,570 B",
    lampLabel: "Lamp LCB1 Binary: 35,800 B",
    expressPct: 100,
    lampPct: 37,
    badge: "2.73x less bandwidth",
    note: "Lower bytes is better",
  },
  {
    label: "CPU Time (500 reads/run)",
    expressLabel: "Express: 109.4 ms",
    lampLabel: "C++ Lamp Wire Cache: 15.6 ms",
    expressPct: 100,
    lampPct: 14,
    badge: "7.01x less CPU",
    note: "Lower CPU time is better",
  },
  {
    label: "Burst Multithreading Wall Time",
    expressLabel: "Express Single-Thread: 571.38 ms",
    lampLabel: "Lamp DynamicWorkerPool: 143.80 ms",
    expressPct: 100,
    lampPct: 25,
    badge: "3.97x faster",
    note: "Lower wall time is better",
  },
  {
    label: "Concurrent Light Read p95 Under Burst",
    expressLabel: "Express Blocked Event Loop: 559.34 ms",
    lampLabel: "Lamp Isolated Pool: 0.44 ms",
    expressPct: 100,
    lampPct: 2,
    badge: "1,265x lower p95",
    note: "Lower tail latency is better",
  },
];

const STACK_LABELS = [
  "Hero",
  "Why Lamp",
  "Code",
  "Benchmarks",
  "Architecture",
];

export function LandingPage() {
  const [copiedCmd, setCopiedCmd] = useState(false);
  const [activeTab, setActiveTab] = useState<(typeof CODE_TABS)[number]["id"]>("routing");
  const [benchAnimated, setBenchAnimated] = useState(false);
  const [activeStack, setActiveStack] = useState(0);
  const slotRefs = useRef<(HTMLDivElement | null)[]>([]);
  const benchRef = useRef<HTMLDivElement | null>(null);

  const heroCmd = "npx create-lamp-app@latest my-app";

  const handleCopyHeroCmd = async () => {
    await navigator.clipboard.writeText(heroCmd);
    setCopiedCmd(true);
    setTimeout(() => setCopiedCmd(false), 1800);
  };

  useEffect(() => {
    const onScroll = () => {
      const mid = window.scrollY + window.innerHeight * 0.4;
      let current = 0;
      slotRefs.current.forEach((el, idx) => {
        if (el && el.offsetTop <= mid) {
          current = idx;
        }
      });
      setActiveStack(current);
    };
    window.addEventListener("scroll", onScroll, { passive: true });
    return () => window.removeEventListener("scroll", onScroll);
  }, []);

  useEffect(() => {
    const el = benchRef.current;
    if (!el) return;
    const observer = new IntersectionObserver(
      (entries) => {
        if (entries.some((entry) => entry.isIntersecting)) {
          setBenchAnimated(true);
        }
      },
      { threshold: 0.2 }
    );
    observer.observe(el);
    return () => observer.disconnect();
  }, []);

  const replayBenchAnimation = () => {
    setBenchAnimated(false);
    requestAnimationFrame(() => {
      setTimeout(() => setBenchAnimated(true), 60);
    });
  };

  const jumpToStack = (index: number) => {
    const el = slotRefs.current[index];
    if (el) {
      window.scrollTo({
        top: el.offsetTop,
        behavior: "smooth",
      });
    }
  };

  const currentTab = CODE_TABS.find((t) => t.id === activeTab) ?? CODE_TABS[0];
  const metrics = PURE_RUNTIME_METRICS;

  return (
    <div className="landing-root">
      {/* Floating minimal controls (No separate header) */}
      <div className="floating-controls">
        <Link to="/docs/concept" className="float-pill">
          <BookOpen size={14} />
          <span>Docs</span>
        </Link>
        <a
          href={GITHUB_URL}
          target="_blank"
          rel="noreferrer"
          className="float-pill"
        >
          <GitHubIcon size={14} />
          <span>GitHub</span>
        </a>
        <ThemeSwitcher />
      </div>

      {/* Vertical Section Stack Indicator */}
      <nav className="stack-dots" aria-label="Section stack navigation">
        {STACK_LABELS.map((label, idx) => (
          <button
            key={label}
            type="button"
            className={`stack-dot ${activeStack === idx ? "active" : ""}`}
            onClick={() => jumpToStack(idx)}
            title={label}
            aria-label={`Jump to ${label}`}
          >
            <span className="dot-label">{label}</span>
            <i />
          </button>
        ))}
      </nav>

      {/* Gentle Section Stack Container */}
      <div className="section-stack">
        {/* STACK 1: Broad Hero Section */}
        <div
          className="stack-slot"
          ref={(el) => {
            slotRefs.current[0] = el;
          }}
        >
          <section className="stack-card hero-card" style={{ zIndex: 1 }}>
            <div className="hero-bg" aria-hidden="true">
              <div className="hero-orb orb-1" />
              <div className="hero-orb orb-2" />
              <div className="hero-grid" />
            </div>

            <div className="hero-inner">
              <div className="hero-badge">
                <LampLogo size={16} />
                <span>Lamp Framework v0.5.1 · C++20 + Embedded V8 + TypeScript</span>
              </div>

              <h1 className="hero-title">
                Drop REST.
                <br />
                <span>Run Binary Operations at Native Speed.</span>
              </h1>

              <p className="hero-subtitle">
                Lamp pairs a modular TypeScript <strong>Router + Registry</strong> SDK with a
                pure-binary <code>LMP1 / LCB1</code> C++20 runtime, elastic{" "}
                <code>DynamicWorkerPool</code> multithreading, and zero-V8 wire caching.
              </p>

              <div className="hero-cmd-box">
                <Terminal size={16} className="cmd-icon" />
                <code>{heroCmd}</code>
                <button
                  type="button"
                  className="cmd-copy-btn"
                  onClick={() => void handleCopyHeroCmd()}
                >
                  {copiedCmd ? <Check size={14} /> : <Copy size={14} />}
                  <span>{copiedCmd ? "Copied!" : "Copy"}</span>
                </button>
              </div>

              <div className="hero-actions">
                <Link to="/docs/concept" className="btn-primary">
                  <span>Read Documentation</span>
                  <ArrowRight size={16} />
                </Link>
                <a
                  href={GITHUB_URL}
                  target="_blank"
                  rel="noreferrer"
                  className="btn-secondary"
                >
                  <GitHubIcon size={16} />
                  <span>View on GitHub</span>
                </a>
              </div>
            </div>
          </section>
        </div>

        {/* STACK 2: Why Lamp Framework Is Best */}
        <div
          className="stack-slot"
          ref={(el) => {
            slotRefs.current[1] = el;
          }}
        >
          <section className="stack-card feature-card-section" style={{ zIndex: 2 }}>
            <div className="section-inner">
              <div className="section-eyebrow">Why Lamp</div>
              <h2 className="section-heading">
                Engineered where Node.js REST hits a wall.
              </h2>
              <div className="features-grid">
                <div className="feat-item bento-span-2">
                  <div className="feat-icon"><Zap size={20} /></div>
                  <h3>Pure-Binary LMP1 / LCB1</h3>
                  <p>
                    14-byte multiplexed frames with string-interned binary payloads cut wire
                    bandwidth by <strong>56%–63%</strong> vs JSON REST.
                  </p>
                </div>
                <div className="feat-item">
                  <div className="feat-icon"><Layers size={20} /></div>
                  <h3>Two-Layer Router &amp; Registry</h3>
                  <p>
                    Separate request structure (<code>createLampRouter</code>) from business
                    logic (<code>createLampRegistry</code>) with arbitrary nesting.
                  </p>
                </div>
                <div className="feat-item">
                  <div className="feat-icon"><Cpu size={20} /></div>
                  <h3>True Multi-Core V8 (ctx.parallel)</h3>
                  <p>
                    Distribute CPU work across C++ <code>DynamicWorkerPool</code> isolates so
                    concurrent reads stay at <strong>1.32 ms p95</strong>.
                  </p>
                </div>
                <div className="feat-item">
                  <div className="feat-icon"><Database size={20} /></div>
                  <h3>Full-Cycle Wire Cache</h3>
                  <p>
                    Cache hits return pre-serialized <code>LCB1</code> bytes directly from C++ in{" "}
                    <strong>0.59 ms</strong>—never touching V8.
                  </p>
                </div>
                <div className="feat-item">
                  <div className="feat-icon"><FileCode2 size={20} /></div>
                  <h3>Native Binary s.file()</h3>
                  <p>
                    Stream <code>Uint8Array</code> and Web <code>File</code> payloads directly in
                    binary frames with zero base64 bloat.
                  </p>
                </div>
                <div className="feat-item bento-span-2">
                  <div className="feat-icon"><ShieldCheck size={20} /></div>
                  <h3>Compile-Time &amp; Native Sanitizer</h3>
                  <p>
                    <code>sanitize()</code> strips unused Node bindings at compile time and
                    isolates or reclaims V8 memory at app, route, registry, or micro-function level.
                  </p>
                </div>
                <div className="feat-item">
                  <div className="feat-icon"><Lock size={20} /></div>
                  <h3>Scoped Errors &amp; Origin Policy</h3>
                  <p>
                    Attach <code>createErrorHandler</code> at registry or route level, with native
                    C++ <code>allowOrigin</code> and RBAC enforcement.
                  </p>
                </div>
              </div>
            </div>
          </section>
        </div>

        {/* STACK 3: Interactive Code Showcase */}
        <div
          className="stack-slot"
          ref={(el) => {
            slotRefs.current[2] = el;
          }}
        >
          <section className="stack-card code-card-section" style={{ zIndex: 3 }}>
            <div className="section-inner">
              <div className="section-eyebrow">Developer Experience</div>
              <h2 className="section-heading">
                TypeScript contracts. Native C++20 execution.
              </h2>

              <div className="code-tabs">
                {CODE_TABS.map((tab) => (
                  <button
                    key={tab.id}
                    type="button"
                    className={`code-tab-btn ${activeTab === tab.id ? "active" : ""}`}
                    onClick={() => setActiveTab(tab.id)}
                  >
                    {tab.label}
                  </button>
                ))}
              </div>

              <div className="showcase-code-wrap">
                <CodeBlock
                  code={currentTab.code}
                  filename={currentTab.filename}
                  language="ts"
                />
              </div>
            </div>
          </section>
        </div>

        {/* STACK 4: Express REST vs Lamp Graphical Animated Comparison */}
        <div
          className="stack-slot"
          ref={(el) => {
            slotRefs.current[3] = el;
            benchRef.current = el;
          }}
        >
          <section className="stack-card bench-card-section" style={{ zIndex: 4 }}>
            <div className="section-inner">
              <div className="bench-header">
                <div>
                  <div className="section-eyebrow">
                    <Gauge size={14} /> Pure Runtime Empirical Benchmark
                  </div>
                  <h2 className="section-heading">Lamp vs Express.js</h2>
                </div>

                <div className="bench-toggle">
                  <button
                    type="button"
                    className="active"
                    onClick={replayBenchAnimation}
                  >
                    <RotateCcw size={13} style={{ marginRight: 6, verticalAlign: "text-bottom" }} />
                    Replay Animated Chart
                  </button>
                </div>
              </div>

              <div className="bench-grid">
                {metrics.map((m, idx) => (
                  <div key={m.label} className={`bench-card ${idx === 0 ? "bento-span-2" : ""}`}>
                    <div className="bench-card-top">
                      <h3>{m.label}</h3>
                      <span className="bench-badge">{m.badge}</span>
                    </div>
                    <div className="bench-bars">
                      <div className="bar-row">
                        <div className="bar-meta">
                          <span>{m.expressLabel}</span>
                        </div>
                        <div className="bar-track">
                          <div
                            className="bar-fill express"
                            style={{ width: `${benchAnimated ? m.expressPct : 0}%` }}
                          />
                        </div>
                      </div>
                      <div className="bar-row">
                        <div className="bar-meta">
                          <strong>{m.lampLabel}</strong>
                        </div>
                        <div className="bar-track">
                          <div
                            className="bar-fill lamp"
                            style={{ width: `${benchAnimated ? m.lampPct : 0}%` }}
                          />
                        </div>
                      </div>
                    </div>
                    <div className="bench-note">{m.note}</div>
                  </div>
                ))}
              </div>
            </div>
          </section>
        </div>

        {/* STACK 5: Architecture & Quick Start */}
        <div
          className="stack-slot stack-slot-last"
          ref={(el) => {
            slotRefs.current[4] = el;
          }}
        >
          <section className="stack-card arch-card-section" style={{ zIndex: 5 }}>
            <div className="section-inner">
              <div className="section-eyebrow">
                <Network size={14} /> End-to-End Architecture
              </div>
              <h2 className="section-heading">
                From CLI scaffold to production binary bundle.
              </h2>

              <div className="pipeline-row">
                <div className="pipe-node">
                  <span>1. Scaffold</span>
                  <code>npx create-lamp-app my-app</code>
                </div>
                <ArrowRight size={18} className="pipe-arrow" />
                <div className="pipe-node">
                  <span>2. Add Modules</span>
                  <code>npx lamp add users/local_users</code>
                </div>
                <ArrowRight size={18} className="pipe-arrow" />
                <div className="pipe-node">
                  <span>3. Watch Mode</span>
                  <code>npm run dev (--watch)</code>
                </div>
                <ArrowRight size={18} className="pipe-arrow" />
                <div className="pipe-node">
                  <span>4. Build &amp; Serve</span>
                  <code>npm run build && npm start</code>
                </div>
              </div>

              <div className="final-cta-card">
                <div>
                  <h3>Ready to build with Lamp?</h3>
                  <p>
                    Dive into the complete documentation covering App Config, Routing,
                    Registries, Error Handlers, Wire Caching, Parallelism, and Client
                    Integration.
                  </p>
                </div>
                <div className="final-cta-actions">
                  <Link to="/docs/concept" className="btn-primary">
                    <span>Explore Docs</span>
                    <ArrowRight size={16} />
                  </Link>
                  <Link to="/docs/quick-start" className="btn-secondary">
                    <span>Quick Start</span>
                  </Link>
                  <a
                    href={GITHUB_URL}
                    target="_blank"
                    rel="noreferrer"
                    className="btn-secondary"
                  >
                    <GitHubIcon size={16} />
                    <span>GitHub</span>
                  </a>
                </div>
              </div>

              <footer className="site-footer">
                <div className="footer-left" style={{ display: "flex", alignItems: "center", gap: 8 }}>
                  <LampLogo size={18} />
                  <span><strong>Lamp Framework</strong> · v0.5.1 · MIT License</span>
                </div>
                <div className="footer-links">
                  <Link to="/docs/concept">Docs</Link>
                  <Link to="/docs/quick-start">Quick Start</Link>
                  <Link to="/docs/client-integration">Client SDK</Link>
                  <a href={GITHUB_URL} target="_blank" rel="noreferrer">
                    GitHub
                  </a>
                </div>
              </footer>
            </div>
          </section>
        </div>
      </div>
    </div>
  );
}
