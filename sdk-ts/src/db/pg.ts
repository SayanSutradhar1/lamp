/**
 * Native C++20 PostgreSQL Wire Protocol v3 Driver (`lamp-app/db/pg`).
 *
 * Provides a `pg` (`node-postgres`) compatible `Pool`, `Client`, `QueryResult`,
 * and `PoolClient` contract backed by `globalThis.Lamp.pg` inside the
 * `lamp_server` native runtime.
 */

export type QueryResultRow = Record<string, unknown>;

export interface FieldDef {
  readonly name: string;
  readonly dataTypeID: number;
}

export interface QueryResult<R extends QueryResultRow = QueryResultRow> {
  readonly rows: R[];
  readonly rowCount: number;
  readonly command: string;
  readonly fields: FieldDef[];
}

export interface QueryConfig<I extends readonly unknown[] = readonly unknown[]> {
  readonly text: string;
  readonly values?: I;
}

export interface ClientConfig {
  readonly host?: string;
  readonly port?: number;
  readonly user?: string;
  readonly password?: string;
  readonly database?: string;
  readonly connectionString?: string;
}

export interface PoolConfig extends ClientConfig {
  readonly max?: number;
}

export interface DatabaseError extends Error {
  readonly code?: string;
  readonly severity?: string;
  readonly detail?: string;
  readonly constraint?: string;
}

export interface NativePgBridge {
  createPool(configOrUri?: PoolConfig | string): number;
  query<R extends QueryResultRow = QueryResultRow>(
    poolId: number,
    sql: string,
    params?: readonly unknown[]
  ): Promise<QueryResult<R>>;
  acquireClient(poolId: number): Promise<number>;
  clientQuery<R extends QueryResultRow = QueryResultRow>(
    clientId: number,
    sql: string,
    params?: readonly unknown[]
  ): Promise<QueryResult<R>>;
  releaseClient(clientId: number): void;
  endPool(poolId: number): Promise<void>;
}

function getNativePg(): NativePgBridge {
  const g = globalThis as unknown as { Lamp?: { pg?: NativePgBridge } };
  const p = g.Lamp?.pg;
  if (!p) {
    throw new Error(
      "lamp-app/db/pg native driver is only available inside the Lamp native runtime (lamp_server)."
    );
  }
  return p;
}

function normalizeQueryArgs(
  textOrConfig: string | QueryConfig,
  values?: readonly unknown[]
): { text: string; values: readonly unknown[] } {
  if (typeof textOrConfig === "string") {
    return { text: textOrConfig, values: values ?? [] };
  }
  return { text: textOrConfig.text, values: textOrConfig.values ?? values ?? [] };
}

export interface PoolClient {
  query<R extends QueryResultRow = QueryResultRow>(
    textOrConfig: string | QueryConfig,
    values?: readonly unknown[]
  ): Promise<QueryResult<R>>;
  release(): void;
}

export class Pool {
  private poolId: number | null = null;
  private readonly config: PoolConfig | string | undefined;

  constructor(config?: PoolConfig | string) {
    this.config = config;
  }

  private ensurePoolId(): number {
    if (this.poolId === null) {
      this.poolId = getNativePg().createPool(this.config);
    }
    return this.poolId;
  }

  async query<R extends QueryResultRow = QueryResultRow>(
    textOrConfig: string | QueryConfig,
    values?: readonly unknown[]
  ): Promise<QueryResult<R>> {
    const { text, values: params } = normalizeQueryArgs(textOrConfig, values);
    return getNativePg().query<R>(this.ensurePoolId(), text, params);
  }

  async connect(): Promise<PoolClient> {
    const clientId = await getNativePg().acquireClient(this.ensurePoolId());
    let released = false;
    return {
      query: async <R extends QueryResultRow = QueryResultRow>(
        textOrConfig: string | QueryConfig,
        values?: readonly unknown[]
      ): Promise<QueryResult<R>> => {
        if (released) {
          throw new Error("Cannot query on a released PoolClient");
        }
        const { text, values: params } = normalizeQueryArgs(textOrConfig, values);
        return getNativePg().clientQuery<R>(clientId, text, params);
      },
      release: () => {
        if (!released) {
          released = true;
          getNativePg().releaseClient(clientId);
        }
      },
    };
  }

  async end(): Promise<void> {
    if (this.poolId !== null) {
      const id = this.poolId;
      this.poolId = null;
      await getNativePg().endPool(id);
    }
  }

  on(_event: string, _listener: (...args: any[]) => void): this {
    return this;
  }
}

export class Client {
  private poolId: number | null = null;
  private clientId: number | null = null;
  private readonly config: ClientConfig | string | undefined;

  constructor(config?: ClientConfig | string) {
    this.config = config;
  }

  async connect(): Promise<void> {
    if (this.clientId !== null) return;
    const pg = getNativePg();
    this.poolId = pg.createPool({
      ...(typeof this.config === "string" ? { connectionString: this.config } : (this.config ?? {})),
      max: 1,
    });
    this.clientId = await pg.acquireClient(this.poolId);
  }

  async query<R extends QueryResultRow = QueryResultRow>(
    textOrConfig: string | QueryConfig,
    values?: readonly unknown[]
  ): Promise<QueryResult<R>> {
    if (this.clientId === null) {
      await this.connect();
    }
    const { text, values: params } = normalizeQueryArgs(textOrConfig, values);
    return getNativePg().clientQuery<R>(this.clientId!, text, params);
  }

  async end(): Promise<void> {
    const pg = getNativePg();
    if (this.clientId !== null) {
      pg.releaseClient(this.clientId);
      this.clientId = null;
    }
    if (this.poolId !== null) {
      const id = this.poolId;
      this.poolId = null;
      await pg.endPool(id);
    }
  }

  on(_event: string, _listener: (...args: any[]) => void): this {
    return this;
  }
}

const defaultExport = {
  Pool,
  Client,
};

export default defaultExport;
