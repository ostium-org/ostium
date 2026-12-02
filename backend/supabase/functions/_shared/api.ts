import { timingSafeEqual } from "node:crypto";

// deno-lint-ignore no-explicit-any
export type Row = Record<string, any>; // Database JSON rows; validated at route boundaries.
export interface Store {
  rows(table: string, filters: Record<string, string>): Promise<Row[]>;
  insert(table: string, row: Row): Promise<void>;
  update(
    table: string,
    filters: Record<string, string>,
    row: Row,
  ): Promise<void>;
  user(token: string): Promise<Row>;
  role(userId: string, role: string): Promise<void>;
}
export interface Settings {
  privateKey?: string;
  issuer?: string;
  audience?: string;
  keyId?: string;
  origins?: string;
}
export class ApiError extends Error {
  constructor(
    public status: number,
    message: string,
  ) {
    super(message);
  }
}
const encoder = new TextEncoder();
export const REPORT_NAMESPACE = "8fc7b31b-f08a-4d13-8b61-899f720f3278";

export function timestamp(value: string): bigint {
  const match =
    /^(\d{4}-\d{2}-\d{2})[Tt ](\d{2}:\d{2}:\d{2})(?:\.(\d+))?([Zz]|[+-]\d{2}:\d{2})$/.exec(
      value,
    );
  if (!match) {
    throw new ApiError(422, "A timezone-aware ISO timestamp is required.");
  }
  const milliseconds = Date.parse(`${match[1]}T${match[2]}${match[4]}`);
  const local = new Date(`${match[1]}T${match[2]}Z`);
  if (
    !Number.isFinite(milliseconds) ||
    !Number.isFinite(local.getTime()) ||
    local.toISOString().slice(0, 19) !== `${match[1]}T${match[2]}`
  ) {
    throw new ApiError(422, "Invalid timestamp.");
  }
  return (
    BigInt(milliseconds) * 1000n +
    BigInt((match[3] ?? "").padEnd(6, "0").slice(0, 6))
  );
}
export function stamp(value: bigint): string {
  const fraction = ((value % 1000000n) + 1000000n) % 1000000n;
  const seconds = (value - fraction) / 1000000n;
  return (
    new Date(Number(seconds) * 1000).toISOString().slice(0, 19) +
    (fraction ? `.${fraction.toString().padStart(6, "0")}` : "") +
    "Z"
  );
}
function uuid(value: unknown): string {
  if (typeof value !== "string") throw new ApiError(422, "A UUID is required.");
  const hex = value.replaceAll("-", "").toLowerCase();
  if (!/^[0-9a-f]{32}$/.test(hex)) throw new ApiError(422, "Invalid UUID.");
  return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(
    16,
    20,
  )}-${hex.slice(20)}`;
}
export async function reportId(
  deviceId: string,
  eventId: string,
): Promise<string> {
  // Match Python json.dumps([device_id, event_id]): comma-space and ensure_ascii=True.
  const pythonJSON =
    `[${JSON.stringify(deviceId)}, ${JSON.stringify(eventId)}]`.replace(
      /[\u007f-\uffff]/g,
      (char) => `\\u${char.charCodeAt(0).toString(16).padStart(4, "0")}`,
    );
  const bytes = Uint8Array.from(
    REPORT_NAMESPACE.replaceAll("-", "").match(/../g)!,
    (b) => parseInt(b, 16),
  );
  const name = encoder.encode(pythonJSON);
  const input = new Uint8Array(bytes.length + name.length);
  input.set(bytes);
  input.set(name, bytes.length);
  const digest = new Uint8Array(
    await crypto.subtle.digest("SHA-1", input),
  ).slice(0, 16);
  digest[6] = (digest[6] & 15) | 80;
  digest[8] = (digest[8] & 63) | 128;
  return uuid(
    Array.from(digest, (b) => b.toString(16).padStart(2, "0")).join(""),
  );
}
function base64url(bytes: Uint8Array): string {
  return btoa(String.fromCharCode(...bytes))
    .replaceAll("+", "-")
    .replaceAll("/", "_")
    .replace(/=+$/, "");
}
export async function signJWT(
  claims: Row,
  settings: Settings,
): Promise<string> {
  if (
    !settings.privateKey ||
    !settings.issuer ||
    !settings.audience ||
    !settings.keyId
  ) {
    throw new ApiError(503, "QR signing is not configured.");
  }
  try {
    const pem = settings.privateKey.replaceAll("\\n", "\n");
    const encoded = pem.replace(
      /-----BEGIN PRIVATE KEY-----|-----END PRIVATE KEY-----|\s/g,
      "",
    );
    const bytes = Uint8Array.from(atob(encoded), (c) => c.charCodeAt(0));
    const key = await crypto.subtle.importKey(
      "pkcs8",
      bytes,
      "Ed25519",
      false,
      ["sign"],
    );
    const header = { alg: "EdDSA", typ: "JWT", kid: settings.keyId };
    const content = [header, claims]
      .map((part) => base64url(encoder.encode(JSON.stringify(part))))
      .join(".");
    const signature = await crypto.subtle.sign(
      "Ed25519",
      key,
      encoder.encode(content),
    );
    return `${content}.${base64url(new Uint8Array(signature))}`;
  } catch {
    throw new ApiError(503, "QR signing is not configured correctly.");
  }
}
function bearer(request: Request): string {
  const parts = (request.headers.get("authorization") ?? "")
    .trim()
    .split(/\s+/);
  if (parts.length !== 2 || parts[0].toLowerCase() !== "bearer" || !parts[1]) {
    throw new ApiError(401, "Missing or invalid bearer token.");
  }
  return parts[1];
}
async function body(request: Request, fields: string[]): Promise<Row> {
  let value;
  try {
    value = await request.json();
  } catch {
    throw new ApiError(422, "Invalid JSON body.");
  }
  if (
    !value ||
    typeof value !== "object" ||
    Array.isArray(value) ||
    Object.keys(value).some((key) => !fields.includes(key)) ||
    fields.some((key) => !(key in value))
  ) {
    throw new ApiError(422, "Missing or unexpected request fields.");
  }
  return value;
}
// Like body(), but `optional` fields may be omitted. Required fields must be
// present; any field outside the two lists is rejected.
async function bodyFields(
  request: Request,
  required: string[],
  optional: string[] = [],
): Promise<Row> {
  let value;
  try {
    value = await request.json();
  } catch {
    throw new ApiError(422, "Invalid JSON body.");
  }
  const allowed = [...required, ...optional];
  if (
    !value ||
    typeof value !== "object" ||
    Array.isArray(value) ||
    Object.keys(value).some((key) => !allowed.includes(key)) ||
    required.some((key) => !(key in value))
  ) {
    throw new ApiError(422, "Missing or unexpected request fields.");
  }
  return value;
}
function action(value: unknown): asserts value is "lock" | "unlock" {
  if (value !== "lock" && value !== "unlock") {
    throw new ApiError(422, "Action must be lock or unlock.");
  }
}
async function activeUser(request: Request, store: Store): Promise<Row> {
  const user = await store.user(bearer(request));
  const profiles = await store.rows("profiles", { id: `eq.${user.id}` });
  if (!profiles[0] || profiles[0].is_active !== true) {
    throw new ApiError(403, "An active profile is required.");
  }
  return { ...user, role: profiles[0].role };
}
async function device(
  request: Request,
  store: Store,
  key: string,
  now: bigint,
): Promise<Row> {
  const token = bearer(request);
  const rows = await store.rows("devices", { device_key: `eq.${key}` });
  const row = rows[0];
  const actual = new Uint8Array(
    await crypto.subtle.digest("SHA-256", encoder.encode(token)),
  );
  const hash = row?.credential_hash;
  const expected =
    typeof hash === "string" && /^[a-f0-9]{64}$/.test(hash)
      ? Uint8Array.from(hash.match(/../g)!, (part) => parseInt(part, 16))
      : new Uint8Array(32);
  const matches = timingSafeEqual(actual, expected);
  // Disabled or not-yet-provisioned devices are never permitted to operate,
  // regardless of whether their credential hash matches.
  if (!matches || !row || !["active", "offline"].includes(row.status)) {
    throw new ApiError(401, "Invalid device credentials.");
  }
  // A successful authenticated request proves the device is reachable: record
  // the heartbeat and promote an offline device back to active.
  const seenAt = stamp(now);
  const patch: Row = { last_seen_at: seenAt };
  if (row.status === "offline") patch.status = "active";
  await store.update("devices", { id: `eq.${row.id}` }, patch);
  return { ...row, ...patch };
}
function sameReport(left: Row, right: Row): boolean {
  return (
    [
      "kind",
      "event_id",
      "command_id",
      "credential_id",
      "action",
      "result",
      "reason",
      "temperature_c",
    ].every((key) => left[key] === right[key]) &&
    typeof left.occurred_at === "string" &&
    timestamp(left.occurred_at) === timestamp(right.occurred_at)
  );
}

//added this so QR and command reports share the same retry and collision handling.
async function recordDeviceReport(
  store: Store,
  deviceId: string,
  metadata: Row,
  buildEvent: () => Promise<Row>,
): Promise<void> {
  const id = await reportId(deviceId, metadata.event_id);
  const alreadyRecorded = async () => {
    const rows = await store.rows("access_events", { id: `eq.${id}` });
    if (!rows.length) return false;
    if (
      rows[0].device_id !== deviceId ||
      !sameReport(rows[0].metadata, metadata)
    ) {
      throw new ApiError(409, "Event ID already used for a different report.");
    }
    return true;
  };
  if (await alreadyRecorded()) return;
  //did this so exact retries still work after the original command or credential changes.
  const event = await buildEvent();
  try {
    await store.insert("access_events", {
      ...event,
      id,
      device_id: deviceId,
      occurred_at: metadata.occurred_at,
      metadata,
    });
  } catch (error) {
    if (!(error instanceof ApiError) || error.status !== 409) throw error;
    if (!(await alreadyRecorded())) {
      throw new ApiError(409, "Report collision; retry delivery.");
    }
  }
}

export function createHandler(
  mode: "user" | "device",
  store: Store,
  options: Settings = {},
  now: () => bigint = () => BigInt(Date.now()) * 1000n,
): (request: Request) => Promise<Response> {
  const settings = {
    issuer: "ostium",
    audience: "ostium-devices",
    keyId: "ostium-qr-1",
    ...options,
  };
  //added this so both command routes use the same queue and expiry.
  async function queueDoorCommand(
    target: Row,
    userId: string,
    requestedAction: "lock" | "unlock",
  ) {
    if (!["active", "offline"].includes(target.status)) {
      throw new ApiError(409, "Door device is not active or offline.");
    }
    const issued = now();
    const command = {
      command_id: crypto.randomUUID(),
      action: requestedAction,
      door_id: target.device_key,
      issued_at: stamp(issued),
      expires_at: stamp(issued + 10000000n),
    };
    await store.insert("access_events", {
      id: command.command_id,
      device_id: target.id,
      unit_id: target.unit_id ?? null,
      user_id: userId,
      event_type: "config_sync",
      occurred_at: command.issued_at,
      metadata: { kind: "door_command", ...command },
    });
    return command;
  }
  return async (request) => {
    const headers = new Headers({
      "Content-Type": "application/json",
      "Cache-Control": "no-store",
      Vary: "Origin",
    });
    const origin = request.headers.get("origin");
    const origins = (settings.origins ?? "*")
      .split(",")
      .map((value) => value.trim());
    if (origin && (origins.includes("*") || origins.includes(origin))) {
      headers.set(
        "Access-Control-Allow-Origin",
        origins.includes("*") ? "*" : origin,
      );
    }
    headers.set(
      "Access-Control-Allow-Headers",
      "authorization, apikey, content-type, x-client-info",
    );
    headers.set("Access-Control-Allow-Methods", "GET, POST, PATCH, OPTIONS");
    const response = (value: unknown, status = 200) =>
      new Response(JSON.stringify(value), { status, headers });
    if (request.method === "OPTIONS") {
      return new Response(null, { status: 204, headers });
    }
    try {
      const path = new URL(request.url).pathname;
      const start = path.indexOf("/api/v1/");
      const route = start < 0 ? "" : path.slice(start);
      let match;
      if (mode === "user") {
        const user = await activeUser(request, store);
        if (
          (match = /^\/api\/v1\/doors\/([^/]+)\/commands$/.exec(route)) &&
          request.method === "POST"
        ) {
          if (!["manager", "admin"].includes(user.role)) {
            throw new ApiError(403, "Manager or admin access required.");
          }
          const input = await body(request, ["action"]);
          action(input.action);
          const door = decodeURIComponent(match[1]);
          const rows = await store.rows("devices", {
            device_key: `eq.${door}`,
          });
          const target = rows[0];
          if (!target) throw new ApiError(404, "Unknown door.");
          return response(
            await queueDoorCommand(target, user.id, input.action),
            201,
          );
        }
        if (
          (match = /^\/api\/v1\/houses\/([^/]+)\/doors\/([^/]+)\/commands$/
            .exec(route)) && request.method === "POST"
        ) {
          //added this so the app can only command a door linked to the selected house.
          if (user.role !== "admin") {
            throw new ApiError(403, "Admin access required.");
          }
          const unitId = uuid(match[1]);
          const deviceId = uuid(match[2]);
          const input = await body(request, ["action"]);
          action(input.action);
          const [units, devices] = await Promise.all([
            store.rows("units", { id: `eq.${unitId}`, is_active: "eq.true" }),
            store.rows("devices", {
              id: `eq.${deviceId}`,
              unit_id: `eq.${unitId}`,
            }),
          ]);
          if (!units.length || !devices.length) {
            throw new ApiError(404, "Door not found on an active house.");
          }
          return response(
            await queueDoorCommand(devices[0], user.id, input.action),
            201,
          );
        }
        if (
          (match = /^\/api\/v1\/houses\/([^/]+)\/qr-credentials$/.exec(
            route,
          )) &&
          request.method === "POST"
        ) {
          const unitId = uuid(match[1]);
          const units = await store.rows("units", {
            id: `eq.${unitId}`,
            is_active: "eq.true",
          });
          if (!units.length) {
            throw new ApiError(404, "Unknown or inactive unit.");
          }
          const issued = now();
          let expires = issued + 60000000n;
          let grant: Row | undefined;
          if (!["manager", "admin"].includes(user.role)) {
            const grants = await store.rows("access_grants", {
              unit_id: `eq.${unitId}`,
              grantee_id: `eq.${user.id}`,
              is_active: "eq.true",
            });
            grant = grants.find(
              (g) =>
                timestamp(g.valid_from) <= issued &&
                (!g.valid_until || timestamp(g.valid_until) > issued),
            );
            if (!grant) throw new ApiError(403, "No current access grant.");
            if (grant.valid_until && timestamp(grant.valid_until) < expires) {
              expires = timestamp(grant.valid_until);
            }
          }
          const jti = crypto.randomUUID();
          const claims = {
            iss: settings.issuer,
            aud: settings.audience,
            sub: user.id,
            unit_id: unitId,
            jti,
            iat: Number(issued) / 1e6,
            exp: Number(expires) / 1e6,
          };
          const payload = await signJWT(claims, settings);
          await store.insert("credentials", {
            id: jti,
            jti,
            grant_id: grant?.id ?? null,
            unit_id: unitId,
            issued_to: user.id,
            issued_by: user.id,
            issued_at: stamp(issued),
            expires_at: stamp(expires),
            payload: { claims, token: payload },
          });
          return response(
            {
              credential_id: jti,
              house_id: unitId,
              payload,
              expires_at: stamp(expires),
            },
            201,
          );
        }
        if (
          (match =
            /^\/api\/v1\/houses\/([^/]+)\/qr-credentials\/([^/]+)\/status$/.exec(
              route,
            )) &&
          request.method === "GET"
        ) {
          //added this because even managers should only confirm their own QR scans.
          const unitId = uuid(match[1]);
          const credentialId = uuid(match[2]);
          const credentials = await store.rows("credentials", {
            id: `eq.${credentialId}`,
            unit_id: `eq.${unitId}`,
            issued_to: `eq.${user.id}`,
          });
          if (!credentials.length) {
            throw new ApiError(404, "Unknown credential.");
          }
          const events = await store.rows("access_events", {
            credential_id: `eq.${credentialId}`,
            unit_id: `eq.${unitId}`,
            user_id: `eq.${user.id}`,
            event_type: "eq.access_granted",
            result: "eq.granted",
            "metadata->>kind": "eq.qr_scan",
          });
          events.sort((a, b) =>
            timestamp(a.occurred_at) < timestamp(b.occurred_at) ? -1 : 1,
          );
          const event = events[0];
          return response({
            credential_id: credentialId,
            house_id: unitId,
            status: event ? "granted" : "pending",
            event: event
              ? { id: event.id, occurred_at: event.occurred_at }
              : null,
          });
        }
        if (
          (match = /^\/api\/v1\/auth\/users\/([^/]+)\/role$/.exec(route)) &&
          request.method === "POST"
        ) {
          if (user.role !== "admin") {
            throw new ApiError(403, "Admin access required.");
          }
          const input = await body(request, ["role"]);
          if (!["tenant", "manager", "admin"].includes(input.role)) {
            throw new ApiError(422, "Invalid role.");
          }
          const id = uuid(match[1]);
          await store.role(id, input.role);
          return response({ detail: `Role for ${id} set to ${input.role}.` });
        }
        if (
          (match = /^\/api\/v1\/houses\/([^/]+)\/access-grants$/.exec(route)) &&
          request.method === "POST"
        ) {
          if (!["manager", "admin"].includes(user.role)) {
            throw new ApiError(403, "Manager or admin access required.");
          }
          const unitId = uuid(match[1]);
          const units = await store.rows("units", {
            id: `eq.${unitId}`,
            is_active: "eq.true",
          });
          if (!units.length)
            throw new ApiError(404, "Unknown or inactive unit.");
          const input = await bodyFields(
            request,
            ["grantee_id"],
            ["grantee_role", "valid_from", "valid_until", "notes"],
          );
          const granteeId = uuid(input.grantee_id);
          const profiles = await store.rows("profiles", {
            id: `eq.${granteeId}`,
          });
          if (!profiles.length) throw new ApiError(404, "Unknown grantee.");
          const granteeRole = input.grantee_role ?? "tenant";
          if (!["tenant", "guest"].includes(granteeRole)) {
            throw new ApiError(422, "Invalid grantee role.");
          }
          let validFrom: string | undefined;
          let validUntil: string | undefined;
          if (input.valid_from !== undefined) {
            validFrom = stamp(timestamp(input.valid_from));
          }
          if (input.valid_until !== undefined) {
            validUntil = stamp(timestamp(input.valid_until));
          }
          if (
            validFrom &&
            validUntil &&
            timestamp(validUntil) <= timestamp(validFrom)
          ) {
            throw new ApiError(422, "valid_until must be after valid_from.");
          }
          const grant: Row = {
            id: crypto.randomUUID(),
            unit_id: unitId,
            grantee_id: granteeId,
            granted_by: user.id,
            grantee_role: granteeRole,
            valid_from: validFrom ?? stamp(now()),
            valid_until: validUntil ?? null,
            is_active: true,
            notes: input.notes ?? null,
          };
          await store.insert("access_grants", grant);
          return response(grant, 201);
        }
        if (
          (match = /^\/api\/v1\/houses\/([^/]+)\/access-grants\/([^/]+)$/.exec(
            route,
          )) &&
          request.method === "PATCH"
        ) {
          if (!["manager", "admin"].includes(user.role)) {
            throw new ApiError(403, "Manager or admin access required.");
          }
          const unitId = uuid(match[1]);
          const grantId = uuid(match[2]);
          const input = await body(request, ["action"]);
          if (!["expire", "activate", "revoke"].includes(input.action)) {
            throw new ApiError(422, "Invalid grant action.");
          }
          const grants = await store.rows("access_grants", {
            id: `eq.${grantId}`,
            unit_id: `eq.${unitId}`,
          });
          const grant = grants[0];
          if (!grant) throw new ApiError(404, "Unknown grant.");
          const patch: Row = {};
          if (input.action === "expire") {
            patch.valid_until = stamp(now());
            patch.is_active = false;
          } else if (input.action === "activate") {
            patch.is_active = true;
            if (!grant.valid_from) patch.valid_from = stamp(now());
          } else {
            patch.is_active = false;
          }
          await store.update("access_grants", { id: `eq.${grantId}` }, patch);
          return response({ ...grant, ...patch });
        }
      } else if (
        (match =
          /^\/api\/v1\/devices\/([^/]+)\/(commands|events|qr-events|temperature)$/.exec(
            route,
          ))
      ) {
        const target = await device(
          request,
          store,
          decodeURIComponent(match[1]),
          now(),
        );
        if (match[2] === "qr-events" && request.method === "POST") {
          const input = await body(request, [
            "event_id",
            "credential_id",
            "result",
            "reason",
            "occurred_at",
          ]);
          if (
            typeof input.event_id !== "string" ||
            !input.event_id.trim() ||
            Array.from(input.event_id).length > 200 ||
            !["granted", "denied"].includes(input.result) ||
            (input.reason !== null && typeof input.reason !== "string") ||
            typeof input.occurred_at !== "string"
          ) {
            throw new ApiError(422, "Invalid QR report.");
          }
          const report: Row = {
            ...input,
            credential_id: uuid(input.credential_id),
            occurred_at: stamp(timestamp(input.occurred_at)),
          };
          await recordDeviceReport(
            store,
            target.id,
            {
              kind: "qr_scan",
              ...report,
            },
            async () => {
              const credentials = await store.rows("credentials", {
                id: `eq.${report.credential_id}`,
              });
              const credential = credentials[0];
              if (!credential) throw new ApiError(404, "Unknown credential.");
              if (
                !target.unit_id ||
                credential.unit_id !== target.unit_id ||
                (credential.device_id && credential.device_id !== target.id)
              ) {
                throw new ApiError(
                  403,
                  "Credential does not belong to this device.",
                );
              }
              const occurred = timestamp(report.occurred_at);
              if (occurred > now()) {
                throw new ApiError(422, "Scan time is in the future.");
              }
              //added this because delayed delivery is allowed, but granted scans must have been valid then.
              if (
                report.result === "granted" &&
                (occurred < timestamp(credential.issued_at) ||
                  occurred >= timestamp(credential.expires_at) ||
                  (credential.is_revoked &&
                    (!credential.revoked_at ||
                      occurred >= timestamp(credential.revoked_at))))
              ) {
                throw new ApiError(
                  422,
                  "Credential was not valid at scan time.",
                );
              }
              return {
                unit_id: credential.unit_id,
                credential_id: credential.id,
                user_id: credential.issued_to,
                event_type:
                  report.result === "granted"
                    ? "access_granted"
                    : "access_denied",
                result: report.result,
                reason: report.reason,
              };
            },
          );
          return response({
            event_id: report.event_id,
            credential_id: report.credential_id,
            recorded: true,
          });
        }
        if (match[2] === "commands" && request.method === "GET") {
          const time = now();
          const rows = await store.rows("access_events", {
            device_id: `eq.${target.id}`,
            event_type: "eq.config_sync",
          });
          const reported = new Set(
            rows
              .filter((r) => r.metadata?.kind === "command_result")
              .map((r) => r.metadata.command_id),
          );
          const commands = rows
            .filter(
              (r) =>
                r.metadata?.kind === "door_command" &&
                !reported.has(r.id) &&
                timestamp(r.metadata.expires_at) > time,
            )
            .map((r) =>
              Object.fromEntries(
                [
                  "command_id",
                  "action",
                  "door_id",
                  "issued_at",
                  "expires_at",
                ].map((key) => [key, r.metadata[key]]),
              ),
            );
          commands.sort((a, b) =>
            timestamp(a.issued_at) < timestamp(b.issued_at)
              ? -1
              : timestamp(a.issued_at) > timestamp(b.issued_at)
                ? 1
                : a.command_id < b.command_id
                  ? -1
                  : a.command_id > b.command_id
                    ? 1
                    : 0,
          );
          return response({ server_time: stamp(time), commands });
        }
        if (match[2] === "events" && request.method === "POST") {
          const input = await body(request, [
            "event_id",
            "command_id",
            "action",
            "result",
            "reason",
            "occurred_at",
          ]);
          action(input.action);
          if (
            typeof input.event_id !== "string" ||
            Array.from(input.event_id).length < 1 ||
            Array.from(input.event_id).length > 200 ||
            !["done", "rejected"].includes(input.result) ||
            (input.reason !== null && typeof input.reason !== "string") ||
            typeof input.occurred_at !== "string"
          ) {
            throw new ApiError(422, "Invalid command report.");
          }
          const report: Row = {
            ...input,
            command_id: uuid(input.command_id),
            occurred_at: stamp(timestamp(input.occurred_at)),
          };
          await recordDeviceReport(
            store,
            target.id,
            {
              kind: "command_result",
              ...report,
            },
            async () => {
              const commands = await store.rows("access_events", {
                id: `eq.${report.command_id}`,
                device_id: `eq.${target.id}`,
                event_type: "eq.config_sync",
                "metadata->>kind": "eq.door_command",
              });
              if (!commands.length) {
                throw new ApiError(404, "Unknown command for this device.");
              }
              if (commands[0].metadata.action !== report.action) {
                throw new ApiError(409, "Command action does not match.");
              }
              return {
                unit_id: target.unit_id ?? null,
                event_type: "config_sync",
              };
            },
          );
          return response({
            event_id: report.event_id,
            command_id: report.command_id,
            recorded: true,
          });
        }
        if (match[2] === "temperature" && request.method === "POST") {
          // Remote temperature sync: the device reports a reading it already
          // sampled on-board, and the backend records it as an access event.
          const input = await body(request, [
            "event_id",
            "temperature_c",
            "occurred_at",
          ]);
          if (
            typeof input.event_id !== "string" ||
            Array.from(input.event_id).length < 1 ||
            Array.from(input.event_id).length > 200 ||
            typeof input.temperature_c !== "number" ||
            !Number.isFinite(input.temperature_c) ||
            input.temperature_c < -40 ||
            input.temperature_c > 125 ||
            typeof input.occurred_at !== "string"
          ) {
            throw new ApiError(422, "Invalid temperature report.");
          }
          const report: Row = {
            ...input,
            occurred_at: stamp(timestamp(input.occurred_at)),
          };
          await recordDeviceReport(
            store,
            target.id,
            {
              kind: "temperature_sync",
              ...report,
            },
            () =>
              Promise.resolve({
                unit_id: target.unit_id ?? null,
                event_type: "temperature_sync",
                result: null,
                reason: null,
              }),
          );
          return response({
            event_id: report.event_id,
            recorded: true,
          });
        }
      }
      throw new ApiError(404, "Unknown endpoint.");
    } catch (error) {
      return response(
        {
          detail:
            error instanceof ApiError ? error.message : "Service unavailable.",
        },
        error instanceof ApiError ? error.status : 502,
      );
    }
  };
}
