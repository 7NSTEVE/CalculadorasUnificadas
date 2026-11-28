// CuadernU Real-Time CRDT Room Durable Object (Phase 3.10)
// Guarantees deterministic commutative/idempotent op-log relay, presence cursors,
// E2EE enforcement (opaque ciphertext relay, never decrypts on server), and share link gating.

export class NotebookRoomDO {
  constructor(state, env) {
    this.state = state;
    this.env = env;
    this.loaded = false;
    /** @type {Map<string, any>} */
    this.opsById = new Map();
    /** @type {Array<any>} */
    this.orderedOps = [];
    /** @type {Map<string, any>} */
    this.presences = new Map();
    /** @type {Map<string, any>} */
    this.shareLinks = new Map();
    this.e2eeEnabled = false;
    this.title = "Cuaderno compartido";
  }

  async ensureLoaded() {
    if (this.loaded) return;
    this.loaded = true;
    const storage = this.state && this.state.storage;
    if (!storage || typeof storage.get !== "function") return;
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
    await storage.put("room_state_v1", {
      e2eeEnabled: this.e2eeEnabled,
      title: this.title,
      orderedOps: this.orderedOps,
      shareLinks: Array.from(this.shareLinks.entries()),
    });
  }

  mergeOps(incomingOps) {
    let applied = 0;
    for (const op of incomingOps || []) {
      if (!op || !op.op_id) continue;
      if (this.opsById.has(op.op_id)) continue;
      this.opsById.set(op.op_id, op);
      this.orderedOps.push(op);
      applied++;
    }
    return applied;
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

    if (request.method === "POST" && url.pathname.endsWith("/config")) {
      const body = await request.json();
      if (typeof body.e2ee === "boolean") this.e2eeEnabled = body.e2ee;
      if (typeof body.title === "string" && body.title.length > 0) this.title = body.title;
      await this.persistState();
      return Response.json({ ok: true, e2ee: this.e2eeEnabled, title: this.title });
    }

    if (request.method === "POST" && url.pathname.endsWith("/sync")) {
      const body = await request.json();
      const applied = this.mergeOps(body.ops);
      if (applied > 0) await this.persistState();
      const delta = this.deltaSince(body.vector_clock || {});
      return Response.json({
        ok: true,
        applied,
        total_ops: this.orderedOps.length,
        delta,
      });
    }

    if (request.method === "POST" && url.pathname.endsWith("/presence")) {
      const body = await request.json();
      if (body && body.replica_id) {
        this.presences.set(body.replica_id, { ...body, updated_at: Date.now() });
      }
      return Response.json({
        ok: true,
        presences: Array.from(this.presences.values()),
      });
    }

    if (request.method === "POST" && url.pathname.endsWith("/share")) {
      const body = await request.json();
      const tokenId = body.token_id || `cushare_${Date.now()}_${Math.random().toString(36).slice(2, 8)}`;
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

    return Response.json({ ok: false, error: "unknown_route" }, { status: 404 });
  }
}
