/**
 * Scoped & Parallel Sanitization helper (`sanitize`).
 *
 * Executes the provided work block inside a sanitized scope. When `parallel: true`
 * is specified inside `lamp_server`, the work is isolated and executed on
 * `core::DynamicWorkerPool` (`V8SubtaskIsolatePool`) and its transient context
 * memory is reclaimed immediately upon completion.
 */

export interface SanitizeOptions {
  readonly parallel?: boolean;
  readonly reclaimMemory?: boolean;
  readonly input?: unknown;
}

export async function sanitize<T>(
  fn: () => T | Promise<T>,
  options: SanitizeOptions = {}
): Promise<T> {
  const g = globalThis as unknown as {
    Lamp?: { sanitize?: <R>(cb: () => R | Promise<R>, opts?: SanitizeOptions) => Promise<R> };
    __lampNativeBridge?: {
      runParallel?: (tasks: Array<{ fn: string; inputJson: string }>) => string[];
      sanitizeMemory?: () => void;
    };
  };

  if (typeof g.Lamp?.sanitize === "function") {
    return g.Lamp.sanitize(fn, options);
  }

  if (options.parallel && typeof g.__lampNativeBridge?.runParallel === "function") {
    const raw = g.__lampNativeBridge.runParallel([
      { fn: fn.toString(), inputJson: JSON.stringify(options.input ?? null) },
    ]);
    return (raw[0] && raw[0].length > 0 ? JSON.parse(raw[0]) : undefined) as T;
  }

  try {
    return await fn();
  } finally {
    if (options.reclaimMemory && typeof g.__lampNativeBridge?.sanitizeMemory === "function") {
      g.__lampNativeBridge.sanitizeMemory();
    }
  }
}
