/**
 * Native C++20 BSON / OP_MSG MongoDB ODM sub-package (`lamp-app/db/mongo`).
 *
 * Provides a Mongoose-compatible `Schema`, `model`, `connect`, `disconnect`,
 * `connection`, and `isValidObjectId` surface backed by `globalThis.Lamp.mongo`
 * inside the `lamp_server` native runtime.
 */

export interface NativeMongoBridge {
  connect(uri: string): Promise<void>;
  disconnect(): Promise<void>;
  isConnected(): boolean;
  isValidObjectId(id: string): boolean;
  insertOne(collection: string, doc: Record<string, unknown>): Promise<Record<string, unknown>>;
  findById(collection: string, id: string): Promise<Record<string, unknown> | null>;
  find(
    collection: string,
    filter?: Record<string, unknown>,
    sort?: Record<string, number>,
    limit?: number
  ): Promise<Array<Record<string, unknown>>>;
  countDocuments(collection: string, filter?: Record<string, unknown>): Promise<number>;
  findByIdAndUpdate(
    collection: string,
    id: string,
    setFields: Record<string, unknown>,
    returnNew?: boolean
  ): Promise<Record<string, unknown> | null>;
  findByIdAndDelete(collection: string, id: string): Promise<Record<string, unknown> | null>;
  createIndexes(collection: string, specs: Array<Record<string, unknown>>): Promise<void>;
  dropDatabase(): Promise<void>;
}

function getNativeMongo(): NativeMongoBridge {
  const g = globalThis as unknown as { Lamp?: { mongo?: NativeMongoBridge } };
  const m = g.Lamp?.mongo;
  if (!m) {
    throw new Error(
      "lamp-app/db/mongo native driver is only available inside the Lamp native runtime (lamp_server)."
    );
  }
  return m;
}

export interface SchemaFieldDef {
  readonly type: StringConstructor | NumberConstructor | BooleanConstructor | DateConstructor | ObjectConstructor | ArrayConstructor;
  readonly required?: boolean;
  readonly unique?: boolean;
  readonly trim?: boolean;
  readonly lowercase?: boolean;
  readonly minlength?: number;
  readonly maxlength?: number;
  readonly enum?: readonly string[];
  readonly default?: unknown;
}

export interface SchemaOptions {
  readonly timestamps?: boolean;
  readonly collection?: string;
}

export type SchemaDefinition = Record<string, SchemaFieldDef | StringConstructor | NumberConstructor | BooleanConstructor | DateConstructor>;

type InferFieldType<F> =
  F extends StringConstructor ? string :
  F extends NumberConstructor ? number :
  F extends BooleanConstructor ? boolean :
  F extends DateConstructor ? Date :
  F extends { enum: readonly (infer E)[] } ? E :
  F extends { type: StringConstructor } ? string :
  F extends { type: NumberConstructor } ? number :
  F extends { type: BooleanConstructor } ? boolean :
  F extends { type: DateConstructor } ? Date :
  unknown;

export type InferSchemaType<TSchema extends Schema<any>> =
  TSchema extends Schema<infer TDef>
    ? { [K in keyof TDef]: InferFieldType<TDef[K]> } & {
        createdAt: Date;
        updatedAt: Date;
      }
    : Record<string, unknown>;

export type HydratedDocument<T> = T & {
  _id: { toString(): string } | string;
};

export class Schema<TDef extends SchemaDefinition = SchemaDefinition> {
  readonly definition: TDef;
  readonly options: SchemaOptions;
  readonly indexes: Array<{ keys: Record<string, 1 | -1>; options?: Record<string, unknown> }> = [];

  constructor(definition: TDef, options: SchemaOptions = {}) {
    this.definition = definition;
    this.options = options;
    for (const [field, spec] of Object.entries(definition)) {
      if (typeof spec === "object" && spec !== null && spec.unique) {
        this.indexes.push({
          keys: { [field]: 1 },
          options: { unique: true, name: `${field}_1` },
        });
      }
    }
  }

  index(keys: Record<string, 1 | -1>, options?: Record<string, unknown>): this {
    this.indexes.push({ keys, options });
    return this;
  }
}

export interface QueryBuilder<TDoc> extends PromiseLike<TDoc[]> {
  sort(spec: Record<string, 1 | -1>): QueryBuilder<TDoc>;
  limit(n: number): QueryBuilder<TDoc>;
  exec(): Promise<TDoc[]>;
}

export interface Model<TRaw = Record<string, unknown>> {
  readonly modelName: string;
  readonly collectionName: string;
  syncIndexes(): Promise<void>;
  create(doc: Partial<TRaw>): Promise<HydratedDocument<TRaw>>;
  findById(id: string): Promise<HydratedDocument<TRaw> | null>;
  find(filter?: Record<string, unknown>): QueryBuilder<HydratedDocument<TRaw>>;
  countDocuments(filter?: Record<string, unknown>): Promise<number>;
  findByIdAndUpdate(
    id: string,
    update: { $set?: Record<string, unknown> } | Record<string, unknown>,
    options?: { returnDocument?: "before" | "after"; new?: boolean; runValidators?: boolean }
  ): Promise<HydratedDocument<TRaw> | null>;
  findByIdAndDelete(id: string): Promise<HydratedDocument<TRaw> | null>;
}

function normalizeCollectionName(name: string, schema: Schema<any>): string {
  if (schema.options.collection) return schema.options.collection;
  const lower = name.toLowerCase();
  return lower.endsWith("s") ? lower : `${lower}s`;
}

function applyFieldTransforms(
  val: unknown,
  spec: SchemaFieldDef | Function
): unknown {
  if (val === undefined || val === null) return val;
  if (typeof spec === "function") return val;
  let v = val;
  if (spec.type === String && typeof v === "string") {
    if (spec.trim) v = v.trim();
    if (spec.lowercase) v = (v as string).toLowerCase();
  }
  return v;
}

export const models: Record<string, Model<any>> = {};

export function model<TRaw = Record<string, unknown>>(
  name: string,
  schema: Schema<any>
): Model<TRaw> {
  if (models[name]) return models[name] as Model<TRaw>;
  const collectionName = normalizeCollectionName(name, schema);

  const m: Model<TRaw> = {
    modelName: name,
    collectionName,

    async syncIndexes(): Promise<void> {
      if (schema.indexes.length === 0) return;
      const specs = schema.indexes.map((idx) => ({
        key: idx.keys,
        name: (idx.options?.name as string | undefined) ?? Object.keys(idx.keys).join("_") + "_1",
        ...(idx.options ?? {}),
      }));
      await getNativeMongo().createIndexes(collectionName, specs);
    },

    async create(input: Partial<TRaw>): Promise<HydratedDocument<TRaw>> {
      const doc: Record<string, unknown> = {};
      const rec = input as Record<string, unknown>;
      for (const [field, rawSpec] of Object.entries(schema.definition)) {
        const spec = rawSpec as SchemaFieldDef | Function;
        let val = rec[field];
        if (val === undefined && typeof spec === "object" && spec !== null && spec.default !== undefined) {
          val = typeof spec.default === "function" ? spec.default() : spec.default;
        }
        val = applyFieldTransforms(val, spec);
        if (val !== undefined) {
          doc[field] = val;
        }
      }
      if (schema.options.timestamps) {
        const now = new Date();
        doc.createdAt = now;
        doc.updatedAt = now;
      }
      const inserted = await getNativeMongo().insertOne(collectionName, doc);
      return inserted as unknown as HydratedDocument<TRaw>;
    },

    async findById(id: string): Promise<HydratedDocument<TRaw> | null> {
      const found = await getNativeMongo().findById(collectionName, id);
      return found as unknown as HydratedDocument<TRaw> | null;
    },

    find(filter: Record<string, unknown> = {}): QueryBuilder<HydratedDocument<TRaw>> {
      let sortSpec: Record<string, number> = {};
      let limitNum = 0;
      const qb: QueryBuilder<HydratedDocument<TRaw>> = {
        sort(spec) {
          sortSpec = spec;
          return qb;
        },
        limit(n) {
          limitNum = n;
          return qb;
        },
        exec() {
          return getNativeMongo().find(collectionName, filter, sortSpec, limitNum) as Promise<
            Array<HydratedDocument<TRaw>>
          >;
        },
        then(onfulfilled, onrejected) {
          return qb.exec().then(onfulfilled, onrejected);
        },
      };
      return qb;
    },

    async countDocuments(filter: Record<string, unknown> = {}): Promise<number> {
      return getNativeMongo().countDocuments(collectionName, filter);
    },

    async findByIdAndUpdate(
      id: string,
      update: { $set?: Record<string, unknown> } | Record<string, unknown>,
      options = {}
    ): Promise<HydratedDocument<TRaw> | null> {
      const rawSet =
        "$set" in update && update.$set && typeof update.$set === "object"
          ? (update.$set as Record<string, unknown>)
          : (update as Record<string, unknown>);
      const setFields: Record<string, unknown> = {};
      for (const [k, v] of Object.entries(rawSet)) {
        if (v === undefined) continue;
        const spec = schema.definition[k];
        setFields[k] = spec ? applyFieldTransforms(v, spec) : v;
      }
      if (schema.options.timestamps) {
        setFields.updatedAt = new Date();
      }
      const returnNew =
        options.returnDocument !== undefined
          ? options.returnDocument === "after"
          : (options.new ?? true);
      const updated = await getNativeMongo().findByIdAndUpdate(
        collectionName,
        id,
        setFields,
        returnNew
      );
      return updated as unknown as HydratedDocument<TRaw> | null;
    },

    async findByIdAndDelete(id: string): Promise<HydratedDocument<TRaw> | null> {
      const deleted = await getNativeMongo().findByIdAndDelete(collectionName, id);
      return deleted as unknown as HydratedDocument<TRaw> | null;
    },
  };

  models[name] = m;
  return m;
}

export async function connect(uri: string, _options?: Record<string, unknown>): Promise<typeof defaultExport> {
  await getNativeMongo().connect(uri);
  return defaultExport;
}

export async function disconnect(): Promise<void> {
  await getNativeMongo().disconnect();
}

export function isValidObjectId(id: string): boolean {
  return getNativeMongo().isValidObjectId(id);
}

export const connection = {
  get readyState(): number {
    try {
      return getNativeMongo().isConnected() ? 1 : 0;
    } catch {
      return 0;
    }
  },
  db: {
    async dropDatabase(): Promise<void> {
      await getNativeMongo().dropDatabase();
    },
  },
};

const defaultExport = {
  Schema,
  model,
  models,
  connect,
  disconnect,
  isValidObjectId,
  connection,
};

export default defaultExport;
