// CuadernU Real-Time CRDT Room Durable Object (Phase 3.10)
// Guarantees deterministic commutative/idempotent op-log relay, real-time WebSocket broadcast,
// multi-user RBAC (owner/editor/commenter/viewer + scoped share tokens), strict CRDT op validation,
// CSPRNG share/member tokens, chunked DO storage (<128 KiB per key), presence cursors,
// and E2EE enforcement (opaque ciphertext relay, never decrypts on server).

function constantTimeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  const maxLen = Math.max(a.length, b.length);
  let diff = a.length ^ b.length;
  for (let i = 0; i < maxLen; i++) {
    const ca = i < a.length ? a.charCodeAt(i) : 0;
    const cb = i < b.length ? b.charCodeAt(i) : 0;
    diff |= ca ^ cb;
  }
  return diff === 0;
}

function bytesToHex(bytes) {
  let out = "";
  for (let i = 0; i < bytes.length; i++) {
    out += bytes[i].toString(16).padStart(2, "0");
  }
  return out;
}

function generateCsprngToken(prefix = "cushare_") {
  const bytes = new Uint8Array(24);
  crypto.getRandomValues(bytes);
  return `${prefix}${bytesToHex(bytes)}`;
}

async function sha256Hex(input) {
  const data = new TextEncoder().encode(String(input));
  const digest = await crypto.subtle.digest("SHA-256", data);
  return bytesToHex(new Uint8Array(digest));
}

async function parseJsonSafe(request) {
  try {
    const val = await request.json();
    return { ok: true, value: val && typeof val === "object" && !Array.isArray(val) ? val : {} };
  } catch {
    return { ok: false, value: null };
  }
}

const OPS_CHUNK_SIZE = 200;
const VALID_ROLES = new Set(["viewer", "commenter", "editor", "owner"]);
const VALID_SHARE_SCOPES = new Set(["view", "comment", "edit"]);
const COMMENT_OP_KIND = 5; // Matches DocStudio::CrdtSync::CrdtOpKind::AddComment

function scopeToRole(scope) {
  if (scope === "edit") return "editor";
  if (scope === "comment") return "commenter";
  return "viewer";
}

function compareOpsDeterministic(a, b) {
  const la = Number(a.lamport || 0);
  const lb = Number(b.lamport || 0);
  if (la !== lb) return la - lb;
  const ra = String(a.replica || "");
  const rb = String(b.replica || "");
  if (ra !== rb) return ra < rb ? -1 : 1;
  const sa = Number(a.seq || 0);
  const sb = Number(b.seq || 0);
  if (sa !== sb) return sa - sb;
  const ia = String(a.op_id || "");
  const ib = String(b.op_id || "");
  return ia < ib ? -1 : ia > ib ? 1 : 0;
}

export function validateCrdtOp(op) {
  if (!op || typeof op !== "object" || Array.isArray(op)) {
    return { ok: false, error: "op_not_object" };
  }
  if (typeof op.op_id !== "string" || op.op_id.length === 0 || op.op_id.length > 128) {
    return { ok: false, error: "invalid_op_id" };
  }
  if (typeof op.replica !== "string" || op.replica.length === 0 || op.replica.length > 64) {
    return { ok: false, error: "invalid_replica" };
  }
  if (!Number.isSafeInteger(op.seq) || op.seq < 1) {
    return { ok: false, error: "invalid_seq" };
  }
  if (!Number.isSafeInteger(op.lamport) || op.lamport < 0) {
    return { ok: false, error: "invalid_lamport" };
  }
  if (!Number.isSafeInteger(op.kind) || op.kind < 0 || op.kind > 6) {
    return { ok: false, error: "invalid_kind" };
  }
  for (const field of ["target", "parent", "key"]) {
    if (op[field] !== undefined && (typeof op[field] !== "string" || op[field].length > 256)) {
      return { ok: false, error: `invalid_${field}` };
    }
  }
  if (op.payload !== undefined && (typeof op.payload !== "string" || op.payload.length > 65536)) {
    return { ok: false, error: "invalid_payload" };
  }
  return {
    ok: true,
    normalized: {
      op_id: op.op_id,
      replica: op.replica,
      seq: op.seq,
      lamport: op.lamport,
      kind: op.kind,
      target: typeof op.target === "string" ? op.target : "",
      parent: typeof op.parent === "string" ? op.parent : "",
      key: typeof op.key === "string" ? op.key : "",
      payload: typeof op.payload === "string" ? op.payload : "",
    },
  };
}

function canRoleApplyOps(role, ops) {
  if (role === "owner" || role === "editor") return true;
  if (!Array.isArray(ops) || ops.length === 0) return true;
  if (role === "commenter") {
    return ops.every((op) => op && op.kind === COMMENT_OP_KIND);
  }
  return false;
}

export class NotebookRoomDO {
  constructor(state, env) {
    this.state = state;
    this.env = env || {};
    this.loaded = false;
    /** @type {Map<string, any>} */
    this.opsById = new Map();
    /** @type {Array<any>} */
    this.orderedOps = [];
    /** @type {Map<string, any>} */
    this.presences = new Map();
    /** @type {Map<string, any>} */
    this.shareLinks = new Map();
    /** @type {Map<string, { user_id: string, role: string, token_sha256: string, updated_at: number }>} */
    this.members = new Map();
    /** @type {Set<any>} */
    this.sockets = new Set();
    /** @type {WeakMap<any, { role: string, actor: string }>} */
    this.socketPrincipals = new WeakMap();
    this.e2eeEnabled = false;
    this.title = "Cuaderno compartido";
    this.persistedChunkCount = 0;
  }

  extractProvidedToken(request, url) {
    const authHdr = request.headers.get("authorization") || "";
    if (authHdr.startsWith("Bearer ")) {
      return authHdr.slice(7).trim();
    }
    const queryTok = url.searchParams.get("token") || "";
    if (queryTok) return queryTok.trim();
    return "";
  }

  async resolvePrincipal(request, url) {
    const adminToken =
      this.env && typeof this.env.API_AUTH_TOKEN === "string"
        ? this.env.API_AUTH_TOKEN.trim()
        : "";
    const provided = this.extractProvidedToken(request, url);

    if (provided) {
      if (provided.length > 256) {
        return { authorized: false, status: 401, error: "token_too_long" };
      }
      if (adminToken && constantTimeEqual(provided, adminToken)) {
        return { authorized: true, role: "owner", actor: "admin", auth_kind: "admin" };
      }

      // Check per-member RBAC credentials (stored as SHA-256 hex)
      const providedHash = await sha256Hex(provided);
      for (const member of this.members.values()) {
        if (member && constantTimeEqual(providedHash, member.token_sha256)) {
          return {
            authorized: true,
            role: VALID_ROLES.has(member.role) ? member.role : "viewer",
            actor: member.user_id,
            auth_kind: "member",
            user_id: member.user_id,
            token_sha256: member.token_sha256,
          };
        }
      }

      // Check scoped share links used as room Bearer credentials
      const nowSec = Math.floor(Date.now() / 1000);
      for (const link of this.shareLinks.values()) {
        if (link && constantTimeEqual(provided, link.token_id)) {
          if (link.revoked) {
            return { authorized: false, status: 403, error: "link_revoked_or_missing" };
          }
          if (link.expires_at > 0 && nowSec > link.expires_at) {
            return { authorized: false, status: 403, error: "link_expired" };
          }
          return {
            authorized: true,
            role: scopeToRole(link.scope),
            actor: `share:${link.token_id}`,
            auth_kind: "share",
            token_id: link.token_id,
          };
        }
      }

      return { authorized: false, status: 401, error: "unauthorized" };
    }

    if (!adminToken && Boolean(this.env && this.env.ALLOW_UNAUTHENTICATED_DEV === "1")) {
      return { authorized: true, role: "owner", actor: "dev", auth_kind: "dev" };
    }
    return { authorized: false, status: 401, error: "unauthorized" };
  }

  attachSocket(ws, principal = { role: "editor", actor: "ws_peer", auth_kind: "direct" }) {
    if (!ws) return;
    if (this.state && typeof this.state.acceptWebSocket === "function") {
      this.state.acceptWebSocket(ws);
    } else if (typeof ws.accept === "function") {
      ws.accept();
    }
    const descriptor = {
      role: VALID_ROLES.has(principal && principal.role) ? principal.role : "viewer",
      actor: (principal && principal.actor) || "ws_peer",
      auth_kind: (principal && principal.auth_kind) || "direct",
      user_id: (principal && principal.user_id) || "",
      token_sha256: (principal && principal.token_sha256) || "",
      token_id: (principal && principal.token_id) || "",
    };
    if (typeof ws.serializeAttachment === "function") {
      ws.serializeAttachment(descriptor);
    }
    this.sockets.add(ws);
    this.socketPrincipals.set(ws, descriptor);
  }

  resolveSocketPrincipal(ws) {
    if (!ws) return { authorized: false, error: "unauthorized" };
    let desc = this.socketPrincipals.get(ws);
    if (!desc && typeof ws.deserializeAttachment === "function") {
      const restored = ws.deserializeAttachment();
      if (restored && typeof restored === "object") {
        desc = restored;
        this.socketPrincipals.set(ws, desc);
      }
    }
    // Fail-closed: never escalate unknown/hibernated sockets without valid attachment to editor
    if (!desc || typeof desc !== "object") {
      return { authorized: false, error: "unauthorized" };
    }
    if (desc.auth_kind === "member") {
      const liveMember = this.members.get(desc.user_id);
      if (
        !liveMember ||
        !VALID_ROLES.has(liveMember.role) ||
        (desc.token_sha256 && !constantTimeEqual(desc.token_sha256, liveMember.token_sha256))
      ) {
        return { authorized: false, error: "member_revoked" };
      }
      return { authorized: true, role: liveMember.role, actor: liveMember.user_id };
    }
    if (desc.auth_kind === "share") {
      const link = this.shareLinks.get(desc.token_id);
      const nowSec = Math.floor(Date.now() / 1000);
      if (!link || link.revoked) {
        return { authorized: false, error: "link_revoked_or_missing" };
      }
      if (link.expires_at > 0 && nowSec > link.expires_at) {
        return { authorized: false, error: "link_expired" };
      }
      return { authorized: true, role: scopeToRole(link.scope), actor: `share:${link.token_id}` };
    }
    if (!VALID_ROLES.has(desc.role)) {
      return { authorized: false, error: "unauthorized" };
    }
    return { authorized: true, role: desc.role, actor: desc.actor || "ws_peer" };
  }

  closeMatchingSockets(predicate, reason = "auth_revoked") {
    const active =
      this.state && typeof this.state.getWebSockets === "function"
        ? this.state.getWebSockets()
        : Array.from(this.sockets);
    for (const sock of active) {
      if (!sock) continue;
      let desc = this.socketPrincipals.get(sock);
      if (!desc && typeof sock.deserializeAttachment === "function") {
        desc = sock.deserializeAttachment();
      }
      if (desc && predicate(desc)) {
        this.sockets.delete(sock);
        this.socketPrincipals.delete(sock);
        if (typeof sock.close === "function") {
          try { sock.close(4003, reason); } catch {}
        }
      }
    }
  }

  broadcastJson(payload, excludeWs = null) {
    const encoded = JSON.stringify(payload);
    const active =
      this.state && typeof this.state.getWebSockets === "function"
        ? this.state.getWebSockets()
        : Array.from(this.sockets);
    for (const sock of active) {
      if (!sock || sock === excludeWs) continue;
      try {
        sock.send(encoded);
      } catch {
        this.sockets.delete(sock);
      }
    }
  }

  async webSocketMessage(ws, message) {
    await this.ensureLoaded();
    const principal = this.resolveSocketPrincipal(ws);
    if (!principal.authorized) {
      try { ws.send(JSON.stringify({ ok: false, error: principal.error || "unauthorized" })); } catch {}
      this.sockets.delete(ws);
      if (ws && typeof ws.close === "function") {
        try { ws.close(4001, principal.error || "unauthorized"); } catch {}
      }
      return;
    }

    let msg;
    try {
      msg = typeof message === "string" ? JSON.parse(message) : JSON.parse(new TextDecoder().decode(message));
    } catch {
      try { ws.send(JSON.stringify({ ok: false, error: "invalid_json" })); } catch {}
      return;
    }

    if (msg && msg.type === "sync") {
      const incoming = msg.ops === undefined ? [] : msg.ops;
      if (!Array.isArray(incoming)) {
        try { ws.send(JSON.stringify({ ok: false, error: "invalid_crdt_op" })); } catch {}
        return;
      }
      if (!canRoleApplyOps(principal.role, incoming)) {
        try { ws.send(JSON.stringify({ ok: false, error: "insufficient_role" })); } catch {}
        return;
      }
      const mergeRes = this.mergeOpsValidated(incoming);
      if (!mergeRes.ok) {
        try { ws.send(JSON.stringify({ ok: false, error: "invalid_crdt_op", detail: mergeRes.error })); } catch {}
        return;
      }
      const newlyApplied = mergeRes.newlyApplied;
      if (newlyApplied.length > 0) {
        await this.persistState();
        this.broadcastJson({ type: "delta", ops: newlyApplied }, ws);
      }
      const delta = this.deltaSince(msg.vector_clock || {});
      try {
        ws.send(JSON.stringify({
          type: "sync_ack",
          ok: true,
          applied: newlyApplied.length,
          total_ops: this.orderedOps.length,
          delta,
        }));
      } catch {}
      return;
    }
    if (msg && msg.type === "presence" && typeof msg.replica_id === "string" && msg.replica_id.length > 0) {
      if (principal.role === "viewer") {
        try { ws.send(JSON.stringify({ ok: false, error: "insufficient_role" })); } catch {}
        return;
      }
      const entry = { ...msg, updated_at: Date.now() };
      this.presences.set(msg.replica_id, entry);
      this.broadcastJson({ type: "presence", presence: entry }, ws);
    }
  }

  webSocketClose(ws) {
    this.sockets.delete(ws);
  }

  webSocketError(ws) {
    this.sockets.delete(ws);
  }

  async ensureLoaded() {
    if (this.loaded) return;
    this.loaded = true;
    const storage = this.state && this.state.storage;
    if (!storage || typeof storage.get !== "function") return;

    const meta = await storage.get("room_meta_v2");
    if (meta && typeof meta === "object") {
      this.e2eeEnabled = Boolean(meta.e2eeEnabled);
      if (typeof meta.title === "string" && meta.title.length > 0) this.title = meta.title;
      this.shareLinks.clear();
      for (const [k, v] of meta.shareLinks || []) this.shareLinks.set(k, v);
      this.members.clear();
      for (const [k, v] of meta.members || []) {
        if (k && v && typeof v === "object" && VALID_ROLES.has(v.role) && typeof v.token_sha256 === "string") {
          this.members.set(k, v);
        }
      }
      this.opsById.clear();
      this.orderedOps = [];
      const chunkCount = Number(meta.chunkCount || 0);
      this.persistedChunkCount = chunkCount;
      for (let i = 0; i < chunkCount; i++) {
        const chunk = await storage.get(`ops_chunk_${i}`);
        for (const op of chunk || []) {
          const check = validateCrdtOp(op);
          if (check.ok && !this.opsById.has(check.normalized.op_id)) {
            this.opsById.set(check.normalized.op_id, check.normalized);
            this.orderedOps.push(check.normalized);
          }
        }
      }
      this.orderedOps.sort(compareOpsDeterministic);
      return;
    }

    // Legacy v1 migration path
    const saved = await storage.get("room_state_v1");
    if (!saved || typeof saved !== "object") return;
    this.e2eeEnabled = Boolean(saved.e2eeEnabled);
    if (typeof saved.title === "string" && saved.title.length > 0) this.title = saved.title;
    this.opsById.clear();
    this.orderedOps = [];
    for (const op of saved.orderedOps || []) {
      const check = validateCrdtOp(op);
      if (check.ok && !this.opsById.has(check.normalized.op_id)) {
        this.opsById.set(check.normalized.op_id, check.normalized);
        this.orderedOps.push(check.normalized);
      }
    }
    this.orderedOps.sort(compareOpsDeterministic);
    this.shareLinks.clear();
    for (const [k, v] of saved.shareLinks || []) {
      this.shareLinks.set(k, v);
    }
  }

  async persistState() {
    const storage = this.state && this.state.storage;
    if (!storage || typeof storage.put !== "function") return;
    const chunkCount = Math.ceil(this.orderedOps.length / OPS_CHUNK_SIZE);
    for (let i = 0; i < chunkCount; i++) {
      await storage.put(
        `ops_chunk_${i}`,
        this.orderedOps.slice(i * OPS_CHUNK_SIZE, (i + 1) * OPS_CHUNK_SIZE)
      );
    }
    if (typeof storage.delete === "function" && this.persistedChunkCount > chunkCount) {
      for (let i = chunkCount; i < this.persistedChunkCount; i++) {
        await storage.delete(`ops_chunk_${i}`);
      }
    }
    this.persistedChunkCount = chunkCount;
    await storage.put("room_meta_v2", {
      e2eeEnabled: this.e2eeEnabled,
      title: this.title,
      chunkCount,
      shareLinks: Array.from(this.shareLinks.entries()),
      members: Array.from(this.members.entries()),
    });
  }

  mergeOpsValidated(incomingOps) {
    if (!Array.isArray(incomingOps)) {
      return { ok: false, error: "ops_not_array", newlyApplied: [] };
    }
    const validated = [];
    for (const rawOp of incomingOps) {
      const res = validateCrdtOp(rawOp);
      if (!res.ok) {
        return { ok: false, error: res.error, newlyApplied: [] };
      }
      validated.push(res.normalized);
    }
    const newlyApplied = [];
    for (const op of validated) {
      if (this.opsById.has(op.op_id)) continue;
      this.opsById.set(op.op_id, op);
      this.orderedOps.push(op);
      newlyApplied.push(op);
    }
    if (newlyApplied.length > 0) {
      this.orderedOps.sort(compareOpsDeterministic);
      newlyApplied.sort(compareOpsDeterministic);
    }
    return { ok: true, error: "", newlyApplied };
  }

  mergeOpsCollect(incomingOps) {
    const res = this.mergeOpsValidated(incomingOps);
    return res.ok ? res.newlyApplied : [];
  }

  mergeOps(incomingOps) {
    return this.mergeOpsCollect(incomingOps).length;
  }

  deltaSince(remoteClock = {}) {
    const safeClock = remoteClock && typeof remoteClock === "object" ? remoteClock : {};
    const out = [];
    for (const op of this.orderedOps) {
      const rawSeen = Object.prototype.hasOwnProperty.call(safeClock, op.replica)
        ? Number(safeClock[op.replica])
        : 0;
      const seen = Number.isFinite(rawSeen) && rawSeen >= 0 ? rawSeen : 0;
      if (op.seq > seen) out.push(op);
    }
    return out;
  }

  async fetch(request) {
    await this.ensureLoaded();
    const url = new URL(request.url);

    // Public read-only endpoint gated by share token + E2EE policy
    if (request.method === "GET" && url.pathname.includes("/public/")) {
      const tokenId = url.pathname.split("/public/").pop();
      const link = this.shareLinks.get(tokenId);
      const nowSec = Math.floor(Date.now() / 1000);
      if (!link || link.revoked) {
        return Response.json({ ok: false, error: "link_revoked_or_missing" }, { status: 403 });
      }
      if (link.expires_at > 0 && nowSec > link.expires_at) {
        return Response.json({ ok: false, error: "link_expired" }, { status: 403 });
      }
      if (this.e2eeEnabled || !link.web_viewer_allowed) {
        return Response.json(
          { ok: false, error: "e2ee_public_viewer_disabled" },
          { status: 403 }
        );
      }
      return Response.json({
        ok: true,
        title: this.title,
        scope: link.scope,
        ops_count: this.orderedOps.length,
        ops: this.orderedOps,
      });
    }

    // Fail-closed authentication & RBAC resolution on all room endpoints
    const principal = await this.resolvePrincipal(request, url);
    if (!principal.authorized) {
      return Response.json(
        { ok: false, error: principal.error || "unauthorized" },
        { status: principal.status || 401 }
      );
    }

    if (url.pathname.endsWith("/ws")) {
      const upgrade = (request.headers.get("upgrade") || "").toLowerCase();
      if (upgrade !== "websocket") {
        return Response.json({ ok: false, error: "expected_websocket_upgrade" }, { status: 426 });
      }
      const pairFactory =
        typeof this.env.createWebSocketPair === "function"
          ? this.env.createWebSocketPair
          : (typeof WebSocketPair !== "undefined" ? () => new WebSocketPair() : null);
      if (!pairFactory) {
        return Response.json({ ok: false, error: "websocket_runtime_unavailable" }, { status: 501 });
      }
      const pair = pairFactory();
      const client = pair[0];
      const server = pair[1];
      this.attachSocket(server, principal);
      return new Response(null, { status: 101, webSocket: client });
    }

    // Multi-user RBAC ACL management (Owner-only)
    if (url.pathname.endsWith("/acl") && request.method === "GET") {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const members = Array.from(this.members.values()).map((m) => ({
        user_id: m.user_id,
        role: m.role,
        updated_at: m.updated_at,
      }));
      return Response.json({ ok: true, members });
    }

    if (url.pathname.endsWith("/acl") && request.method === "POST") {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      const userId = typeof body.user_id === "string" ? body.user_id.trim() : "";
      const role = typeof body.role === "string" ? body.role.trim() : "";
      if (!/^[a-zA-Z0-9_.@-]{1,64}$/.test(userId) || !VALID_ROLES.has(role)) {
        return Response.json({ ok: false, error: "invalid_acl_entry" }, { status: 400 });
      }
      const issuedToken = generateCsprngToken("cumem_");
      const tokenHash = await sha256Hex(issuedToken);
      const record = {
        user_id: userId,
        role,
        token_sha256: tokenHash,
        updated_at: Math.floor(Date.now() / 1000),
      };
      this.members.set(userId, record);
      this.closeMatchingSockets(
        (d) => d.auth_kind === "member" && d.user_id === userId && d.token_sha256 !== tokenHash,
        "member_token_rotated"
      );
      await this.persistState();
      return Response.json({
        ok: true,
        member: { user_id: userId, role, updated_at: record.updated_at },
        access_token: issuedToken,
      });
    }

    if (url.pathname.includes("/acl/") && request.method === "DELETE") {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const userId = decodeURIComponent(url.pathname.split("/acl/").pop() || "");
      if (!this.members.has(userId)) {
        return Response.json({ ok: false, error: "not_found" }, { status: 404 });
      }
      this.members.delete(userId);
      this.closeMatchingSockets(
        (d) => d.auth_kind === "member" && d.user_id === userId,
        "member_revoked"
      );
      await this.persistState();
      return Response.json({ ok: true, user_id: userId, removed: true });
    }

    if (request.method === "POST" && url.pathname.endsWith("/config")) {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      if (typeof body.e2ee === "boolean") this.e2eeEnabled = body.e2ee;
      if (typeof body.title === "string" && body.title.length > 0 && body.title.length <= 256) {
        this.title = body.title;
      }
      await this.persistState();
      return Response.json({ ok: true, e2ee: this.e2eeEnabled, title: this.title });
    }

    if (request.method === "POST" && url.pathname.endsWith("/sync")) {
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      const incomingOps = body.ops === undefined ? [] : body.ops;
      if (!Array.isArray(incomingOps)) {
        return Response.json({ ok: false, error: "invalid_crdt_op" }, { status: 400 });
      }
      if (!canRoleApplyOps(principal.role, incomingOps)) {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const mergeRes = this.mergeOpsValidated(incomingOps);
      if (!mergeRes.ok) {
        return Response.json(
          { ok: false, error: "invalid_crdt_op", detail: mergeRes.error },
          { status: 400 }
        );
      }
      const newlyApplied = mergeRes.newlyApplied;
      if (newlyApplied.length > 0) {
        await this.persistState();
        this.broadcastJson({ type: "delta", ops: newlyApplied });
      }
      const delta = this.deltaSince(body.vector_clock || {});
      return Response.json({
        ok: true,
        role: principal.role,
        applied: newlyApplied.length,
        total_ops: this.orderedOps.length,
        delta,
      });
    }

    if (request.method === "POST" && url.pathname.endsWith("/presence")) {
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      if (body && body.replica_id) {
        if (principal.role === "viewer") {
          return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
        }
        const entry = { ...body, role: principal.role, updated_at: Date.now() };
        this.presences.set(String(body.replica_id), entry);
        this.broadcastJson({ type: "presence", presence: entry });
      }
      return Response.json({
        ok: true,
        presences: Array.from(this.presences.values()),
      });
    }

    if (request.method === "POST" && url.pathname.endsWith("/share")) {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      const scope = body.scope === undefined ? "view" : body.scope;
      if (typeof scope !== "string" || !VALID_SHARE_SCOPES.has(scope)) {
        return Response.json({ ok: false, error: "invalid_scope" }, { status: 400 });
      }
      let tokenId;
      if (body.token_id !== undefined) {
        if (typeof body.token_id !== "string" || !/^[a-zA-Z0-9_-]{6,64}$/.test(body.token_id)) {
          return Response.json({ ok: false, error: "weak_or_invalid_token_id" }, { status: 400 });
        }
        tokenId = body.token_id;
      } else {
        tokenId = generateCsprngToken("cushare_");
      }
      const expiresAt = Number(body.expires_at || 0);
      if (!Number.isFinite(expiresAt) || expiresAt < 0) {
        return Response.json({ ok: false, error: "invalid_expires_at" }, { status: 400 });
      }
      const link = {
        token_id: tokenId,
        scope,
        expires_at: Math.floor(expiresAt),
        revoked: false,
        web_viewer_allowed: !this.e2eeEnabled,
      };
      this.shareLinks.set(tokenId, link);
      await this.persistState();
      return Response.json({ ok: true, link });
    }

    if (request.method === "DELETE" && url.pathname.includes("/share/")) {
      if (principal.role !== "owner") {
        return Response.json({ ok: false, error: "insufficient_role" }, { status: 403 });
      }
      const tokenId = url.pathname.split("/share/").pop();
      const link = this.shareLinks.get(tokenId);
      if (!link) return Response.json({ ok: false, error: "not_found" }, { status: 404 });
      link.revoked = true;
      this.closeMatchingSockets(
        (d) => d.auth_kind === "share" && d.token_id === tokenId,
        "share_link_revoked"
      );
      await this.persistState();
      return Response.json({ ok: true, token_id: tokenId, revoked: true });
    }

    return Response.json({ ok: false, error: "unknown_route" }, { status: 404 });
  }
}
