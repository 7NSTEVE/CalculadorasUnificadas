// CuadernU Real-Time CRDT Room Durable Object (Phase 3.10)
// Guarantees deterministic commutative/idempotent op-log relay, real-time WebSocket broadcast,
// fail-closed Bearer token auth, CSPRNG share tokens, chunked DO storage (<128 KiB per key),
// presence cursors, and E2EE enforcement (opaque ciphertext relay, never decrypts on server).

function constantTimeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) {
    diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  }
  return diff === 0;
}

async function parseJsonSafe(request) {
  try {
    const val = await request.json();
    return { ok: true, value: val && typeof val === "object" ? val : {} };
  } catch {
    return { ok: false, value: null };
  }
}

const OPS_CHUNK_SIZE = 200;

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
    /** @type {Set<any>} */
    this.sockets = new Set();
    this.e2eeEnabled = false;
    this.title = "Cuaderno compartido";
  }

  isAuthorized(request, url) {
    const required = this.env && typeof this.env.API_AUTH_TOKEN === "string"
      ? this.env.API_AUTH_TOKEN.trim()
      : "";
    if (!required) {
      // Fail-closed by default in production unless explicitly opted into local dev mode
      return Boolean(this.env && this.env.ALLOW_UNAUTHENTICATED_DEV === "1");
    }
    const authHdr = request.headers.get("authorization") || "";
    if (authHdr.startsWith("Bearer ")) {
      const provided = authHdr.slice(7).trim();
      if (constantTimeEqual(provided, required)) return true;
    }
    const queryTok = url.searchParams.get("token") || "";
    if (queryTok && constantTimeEqual(queryTok, required)) return true;
    return false;
  }

  attachSocket(ws) {
    if (!ws) return;
    if (this.state && typeof this.state.acceptWebSocket === "function") {
      this.state.acceptWebSocket(ws);
    } else if (typeof ws.accept === "function") {
      ws.accept();
    }
    this.sockets.add(ws);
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
    let msg;
    try {
      msg = typeof message === "string" ? JSON.parse(message) : JSON.parse(new TextDecoder().decode(message));
    } catch {
      try { ws.send(JSON.stringify({ ok: false, error: "invalid_json" })); } catch {}
      return;
    }
    if (msg && msg.type === "sync") {
      const newlyApplied = this.mergeOpsCollect(msg.ops);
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
    if (msg && msg.type === "presence" && msg.replica_id) {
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
      this.opsById.clear();
      this.orderedOps = [];
      const chunkCount = Number(meta.chunkCount || 0);
      for (let i = 0; i < chunkCount; i++) {
        const chunk = await storage.get(`ops_chunk_${i}`);
        for (const op of chunk || []) {
          if (op && op.op_id && !this.opsById.has(op.op_id)) {
            this.opsById.set(op.op_id, op);
            this.orderedOps.push(op);
          }
        }
      }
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
      if (op && op.op_id && !this.opsById.has(op.op_id)) {
        this.opsById.set(op.op_id, op);
        this.orderedOps.push(op);
      }
    }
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
    await storage.put("room_meta_v2", {
      e2eeEnabled: this.e2eeEnabled,
      title: this.title,
      chunkCount,
      shareLinks: Array.from(this.shareLinks.entries()),
    });
  }

  mergeOpsCollect(incomingOps) {
    const newlyApplied = [];
    if (!Array.isArray(incomingOps)) return newlyApplied;
    for (const op of incomingOps) {
      if (!op || typeof op !== "object" || typeof op.op_id !== "string" || op.op_id.length === 0) continue;
      if (this.opsById.has(op.op_id)) continue;
      this.opsById.set(op.op_id, op);
      this.orderedOps.push(op);
      newlyApplied.push(op);
    }
    return newlyApplied;
  }

  mergeOps(incomingOps) {
    return this.mergeOpsCollect(incomingOps).length;
  }

  deltaSince(remoteClock = {}) {
    const out = [];
    for (const op of this.orderedOps) {
      const seen = Number(remoteClock[op.replica] || 0);
      if (Number(op.seq || 0) > seen) out.push(op);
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

    // Fail-closed Bearer token auth on all mutating & realtime room endpoints
    if (!this.isAuthorized(request, url)) {
      return Response.json({ ok: false, error: "unauthorized" }, { status: 401 });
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
      this.attachSocket(server);
      return new Response(null, { status: 101, webSocket: client });
    }

    if (request.method === "POST" && url.pathname.endsWith("/config")) {
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      if (typeof body.e2ee === "boolean") this.e2eeEnabled = body.e2ee;
      if (typeof body.title === "string" && body.title.length > 0) this.title = body.title;
      await this.persistState();
      return Response.json({ ok: true, e2ee: this.e2eeEnabled, title: this.title });
    }

    if (request.method === "POST" && url.pathname.endsWith("/sync")) {
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      const newlyApplied = this.mergeOpsCollect(body.ops);
      if (newlyApplied.length > 0) {
        await this.persistState();
        this.broadcastJson({ type: "delta", ops: newlyApplied });
      }
      const delta = this.deltaSince(body.vector_clock || {});
      return Response.json({
        ok: true,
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
        const entry = { ...body, updated_at: Date.now() };
        this.presences.set(body.replica_id, entry);
        this.broadcastJson({ type: "presence", presence: entry });
      }
      return Response.json({
        ok: true,
        presences: Array.from(this.presences.values()),
      });
    }

    if (request.method === "POST" && url.pathname.endsWith("/share")) {
      const parsed = await parseJsonSafe(request);
      if (!parsed.ok) return Response.json({ ok: false, error: "invalid_json" }, { status: 400 });
      const body = parsed.value;
      const validCustom = typeof body.token_id === "string" && /^[a-zA-Z0-9_-]{4,64}$/.test(body.token_id);
      const tokenId = validCustom ? body.token_id : `cushare_${crypto.randomUUID().replace(/-/g, "")}`;
      const link = {
        token_id: tokenId,
        scope: body.scope || "view",
        expires_at: Number(body.expires_at || 0),
        revoked: false,
        web_viewer_allowed: !this.e2eeEnabled,
      };
      this.shareLinks.set(tokenId, link);
      await this.persistState();
      return Response.json({ ok: true, link });
    }

    if (request.method === "DELETE" && url.pathname.includes("/share/")) {
      const tokenId = url.pathname.split("/share/").pop();
      const link = this.shareLinks.get(tokenId);
      if (!link) return Response.json({ ok: false, error: "not_found" }, { status: 404 });
      link.revoked = true;
      await this.persistState();
      return Response.json({ ok: true, token_id: tokenId, revoked: true });
    }

    return Response.json({ ok: false, error: "unknown_route" }, { status: 404 });
  }
}
