import test from "node:test";
import assert from "node:assert/strict";
import worker, { NotebookRoomDO } from "../src/index.mjs";

function createMockEnv(extraEnv = {}) {
  const effectiveEnv = {
    ...(extraEnv.API_AUTH_TOKEN || extraEnv.ALLOW_UNAUTHENTICATED_DEV !== undefined
      ? {}
      : { ALLOW_UNAUTHENTICATED_DEV: "1" }),
    ...extraEnv,
  };
  const rooms = new Map();
  const storages = new Map();
  function makeStorage(id) {
    if (!storages.has(id)) storages.set(id, new Map());
    const backing = storages.get(id);
    return {
      async get(k) { return backing.has(k) ? structuredClone(backing.get(k)) : undefined; },
      async put(k, v) { backing.set(k, structuredClone(v)); },
      async delete(k) { backing.delete(k); },
    };
  }
  return {
    ...effectiveEnv,
    evictRoom(id) {
      rooms.delete(id);
    },
    getRoom(id) {
      return rooms.get(id);
    },
    NOTEBOOK_ROOM: {
      idFromName(name) {
        return name;
      },
      get(id) {
        if (!rooms.has(id)) rooms.set(id, new NotebookRoomDO({ storage: makeStorage(id) }, effectiveEnv));
        return rooms.get(id);
      },
    },
  };
}

test("Cloudflare Worker /health returns 200 ok", async () => {
  const env = createMockEnv();
  const resp = await worker.fetch(new Request("https://cloud.cuadernu.app/health"), env);
  assert.equal(resp.status, 200);
  const body = await resp.json();
  assert.equal(body.ok, true);
  assert.equal(body.service, "cuadernu-cloud");
});

test("Durable Object CRDT delta sync converges across two replicas without data loss", async () => {
  const env = createMockEnv();
  const opsA = [
    { op_id: "win:1", seq: 1, lamport: 1, replica: "win", kind: 0, target: "p1", parent: "ROOT", key: "", payload: "" },
    { op_id: "win:2", seq: 2, lamport: 2, replica: "win", kind: 4, target: "o1", parent: "p1", key: "text", payload: "Ley de Gauss" },
  ];
  const opsB = [
    { op_id: "ipad:1", seq: 1, lamport: 1, replica: "ipad", kind: 0, target: "p2", parent: "ROOT", key: "", payload: "" },
    { op_id: "ipad:2", seq: 2, lamport: 2, replica: "ipad", kind: 4, target: "o2", parent: "p2", key: "text", payload: "Potencial electrico" },
  ];

  // Push from A
  const r1 = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/fisica3/sync", {
      method: "POST",
      body: JSON.stringify({ ops: opsA, vector_clock: { win: 2 } }),
    }),
    env
  );
  assert.equal((await r1.json()).applied, 2);

  // Push from B and receive A's delta
  const r2 = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/fisica3/sync", {
      method: "POST",
      body: JSON.stringify({ ops: opsB, vector_clock: { ipad: 2 } }),
    }),
    env
  );
  const d2 = await r2.json();
  assert.equal(d2.applied, 2);
  assert.equal(d2.total_ops, 4);
  assert.equal(d2.delta.length, 2);
  assert.equal(d2.delta[0].replica, "win");

  // Idempotent duplicate push
  const r3 = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/fisica3/sync", {
      method: "POST",
      body: JSON.stringify({ ops: opsA, vector_clock: { win: 2, ipad: 2 } }),
    }),
    env
  );
  const d3 = await r3.json();
  assert.equal(d3.applied, 0);
  assert.equal(d3.delta.length, 0);
});

test("Public web viewer renders shared notebook HTML and blocks revoked or E2EE notebooks", async () => {
  const env = createMockEnv();
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/nb1/config", {
      method: "POST",
      body: JSON.stringify({ title: "Apuntes <Seguro>", e2ee: false }),
    }),
    env
  );
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/nb1/sync", {
      method: "POST",
      body: JSON.stringify({
        ops: [{ op_id: "u1:1", seq: 1, lamport: 1, replica: "u1", kind: 4, target: "t1", parent: "p1", key: "text", payload: "Teorema de Stokes" }],
      }),
    }),
    env
  );
  const shareResp = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/nb1/share", {
      method: "POST",
      body: JSON.stringify({ token_id: "tok_ok", scope: "view" }),
    }),
    env
  );
  assert.equal((await shareResp.json()).ok, true);

  // Public view works and escapes HTML safely
  const viewResp = await worker.fetch(new Request("https://cloud.cuadernu.app/view/nb1/tok_ok"), env);
  assert.equal(viewResp.status, 200);
  const html = await viewResp.text();
  assert.ok(html.includes("Teorema de Stokes"));
  assert.ok(html.includes("&lt;Seguro&gt;"));

  // Enabling E2EE immediately blocks public web viewer (403)
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/nb1/config", {
      method: "POST",
      body: JSON.stringify({ e2ee: true }),
    }),
    env
  );
  const blockedResp = await worker.fetch(new Request("https://cloud.cuadernu.app/view/nb1/tok_ok"), env);
  assert.equal(blockedResp.status, 403);
  assert.ok((await blockedResp.text()).includes("e2ee_public_viewer_disabled"));

  // Disabling E2EE and revoking link also blocks with 403
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/nb1/config", {
      method: "POST",
      body: JSON.stringify({ e2ee: false }),
    }),
    env
  );
  await worker.fetch(new Request("https://cloud.cuadernu.app/api/notebooks/nb1/share/tok_ok", { method: "DELETE" }), env);
  const revokedResp = await worker.fetch(new Request("https://cloud.cuadernu.app/view/nb1/tok_ok"), env);
  assert.equal(revokedResp.status, 403);
});

test("Durable Object state survives eviction and reloads CRDT ops, share links, and E2EE flags from storage", async () => {
  const env = createMockEnv();
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/persist_nb/config", {
      method: "POST",
      body: JSON.stringify({ title: "Termodinamica II", e2ee: false }),
    }),
    env
  );
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/persist_nb/sync", {
      method: "POST",
      body: JSON.stringify({
        ops: [{ op_id: "r1:1", seq: 1, lamport: 1, replica: "r1", kind: 4, target: "t1", parent: "p1", key: "text", payload: "Entropia" }],
      }),
    }),
    env
  );
  await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/persist_nb/share", {
      method: "POST",
      body: JSON.stringify({ token_id: "tok_persist", scope: "view" }),
    }),
    env
  );

  // Evict in-memory Durable Object instance completely to simulate hibernation/restart
  env.evictRoom("persist_nb");

  const afterEvict = await worker.fetch(new Request("https://cloud.cuadernu.app/view/persist_nb/tok_persist"), env);
  assert.equal(afterEvict.status, 200);
  const html = await afterEvict.text();
  assert.ok(html.includes("Termodinamica II"));
  assert.ok(html.includes("Entropia"));
});

test("Bearer token auth guards mutating routes (401 on missing/invalid, 200 on valid) while public viewer stays open", async () => {
  const SECRET = "cuadernu_live_secret_token_2026";
  const env = createMockEnv({ API_AUTH_TOKEN: SECRET });

  // Unauthenticated mutation -> 401
  const noAuth = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/sec1/config", {
      method: "POST",
      body: JSON.stringify({ title: "Secreto", e2ee: false }),
    }),
    env
  );
  assert.equal(noAuth.status, 401);

  // Wrong Bearer token -> 401
  const wrongAuth = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/sec1/sync", {
      method: "POST",
      headers: { Authorization: "Bearer wrong_token_000" },
      body: JSON.stringify({ ops: [] }),
    }),
    env
  );
  assert.equal(wrongAuth.status, 401);

  // Valid Bearer token -> 200
  const okCfg = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/sec1/config", {
      method: "POST",
      headers: { Authorization: `Bearer ${SECRET}` },
      body: JSON.stringify({ title: "Cuaderno Protegido", e2ee: false }),
    }),
    env
  );
  assert.equal(okCfg.status, 200);

  const okShare = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/sec1/share", {
      method: "POST",
      headers: { Authorization: `Bearer ${SECRET}` },
      body: JSON.stringify({ token_id: "tok_pub_1", scope: "view" }),
    }),
    env
  );
  assert.equal(okShare.status, 200);

  // Public read-only viewer does NOT require API_AUTH_TOKEN (gated by share token)
  const pubResp = await worker.fetch(new Request("https://cloud.cuadernu.app/view/sec1/tok_pub_1"), env);
  assert.equal(pubResp.status, 200);
  assert.ok((await pubResp.text()).includes("Cuaderno Protegido"));
});

test("Real-time WebSocket CRDT push broadcasts new deltas to peers without echoing sender", async () => {
  const SECRET = "ws_room_secret_99";
  const env = createMockEnv({ API_AUTH_TOKEN: SECRET });

  function makeMockSocket() {
    return {
      accepted: false,
      sent: [],
      accept() { this.accepted = true; },
      send(data) { this.sent.push(JSON.parse(data)); },
    };
  }

  // Missing Upgrade header -> 426
  const badUpgrade = await worker.fetch(
    new Request("https://cloud.cuadernu.app/api/notebooks/ws_room/ws", {
      headers: { Authorization: `Bearer ${SECRET}` },
    }),
    env
  );
  assert.equal(badUpgrade.status, 426);

  const room = env.getRoom("ws_room");
  assert.ok(room);
  const wsA = makeMockSocket();
  const wsB = makeMockSocket();
  room.attachSocket(wsA);
  room.attachSocket(wsB);
  assert.equal(wsA.accepted, true);
  assert.equal(wsB.accepted, true);

  // Peer A pushes CRDT op over WebSocket -> Peer B receives delta push, Peer A gets sync_ack only
  await room.webSocketMessage(
    wsA,
    JSON.stringify({
      type: "sync",
      ops: [{ op_id: "wsA:1", seq: 1, lamport: 1, replica: "wsA", kind: 4, target: "n1", parent: "p1", key: "text", payload: "Maxwell" }],
      vector_clock: { wsA: 1 },
    })
  );

  assert.equal(wsA.sent.length, 1);
  assert.equal(wsA.sent[0].type, "sync_ack");
  assert.equal(wsA.sent[0].applied, 1);

  assert.equal(wsB.sent.length, 1);
  assert.equal(wsB.sent[0].type, "delta");
  assert.equal(wsB.sent[0].ops.length, 1);
  assert.equal(wsB.sent[0].ops[0].payload, "Maxwell");

  // Presence broadcast reaches Peer B
  await room.webSocketMessage(wsA, JSON.stringify({ type: "presence", replica_id: "wsA", x: 120, y: 80 }));
  assert.equal(wsB.sent.length, 2);
  assert.equal(wsB.sent[1].type, "presence");

  // Closing wsB stops further broadcasts to it
  room.webSocketClose(wsB);
  await room.webSocketMessage(
    wsA,
    JSON.stringify({
      type: "sync",
      ops: [{ op_id: "wsA:2", seq: 2, lamport: 2, replica: "wsA", kind: 4, target: "n2", parent: "p1", key: "text", payload: "Faraday" }],
      vector_clock: { wsA: 2 },
    })
  );
  assert.equal(wsB.sent.length, 2);
});

test("Multi-user RBAC (owner/editor/commenter/viewer) and scoped share tokens enforce strict least privilege across eviction", async () => {
  const OWNER_SECRET = "owner_master_secret_2026";
  const env = createMockEnv({ API_AUTH_TOKEN: OWNER_SECRET });
  const base = "https://cloud.cuadernu.app/api/notebooks/rbac_room";

  // Provision editor, commenter, and viewer member tokens
  async function grantRole(userId, role) {
    const r = await worker.fetch(
      new Request(`${base}/acl`, {
        method: "POST",
        headers: { Authorization: `Bearer ${OWNER_SECRET}` },
        body: JSON.stringify({ user_id: userId, role }),
      }),
      env
    );
    assert.equal(r.status, 200);
    const j = await r.json();
    assert.match(j.access_token, /^cumem_[0-9a-f]{48}$/);
    return j.access_token;
  }

  const editorTok = await grantRole("ana_editor", "editor");
  const commenterTok = await grantRole("luis_commenter", "commenter");
  const viewerTok = await grantRole("eva_viewer", "viewer");

  // Evict room to verify hashed ACL credentials survive Durable Object reload
  env.evictRoom("rbac_room");

  // Editor can sync arbitrary CRDT edit ops (kind=4), but CANNOT change /config, /acl, or /share
  const editSync = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${editorTok}` },
      body: JSON.stringify({
        ops: [{ op_id: "ed:1", seq: 1, lamport: 10, replica: "ed", kind: 4, target: "o1", parent: "p1", key: "text", payload: "Ecuacion de onda" }],
      }),
    }),
    env
  );
  assert.equal(editSync.status, 200);
  assert.equal((await editSync.json()).applied, 1);

  const editorBlockedCfg = await worker.fetch(
    new Request(`${base}/config`, {
      method: "POST",
      headers: { Authorization: `Bearer ${editorTok}` },
      body: JSON.stringify({ e2ee: true }),
    }),
    env
  );
  assert.equal(editorBlockedCfg.status, 403);

  const editorBlockedShare = await worker.fetch(
    new Request(`${base}/share`, {
      method: "POST",
      headers: { Authorization: `Bearer ${editorTok}` },
      body: JSON.stringify({ scope: "view" }),
    }),
    env
  );
  assert.equal(editorBlockedShare.status, 403);

  // Commenter can add comments (kind=5), CANNOT mutate strokes/pages/props (kind=4)
  const commenterBadEdit = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${commenterTok}` },
      body: JSON.stringify({
        ops: [{ op_id: "cm:bad", seq: 1, lamport: 11, replica: "cm", kind: 4, target: "o1", parent: "p1", key: "text", payload: "Hack" }],
      }),
    }),
    env
  );
  assert.equal(commenterBadEdit.status, 403);

  const commenterOkComment = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${commenterTok}` },
      body: JSON.stringify({
        ops: [{ op_id: "cm:1", seq: 1, lamport: 12, replica: "cm", kind: 5, target: "thr1", parent: "p1", key: "Ana", payload: "Revisar unidades" }],
      }),
    }),
    env
  );
  assert.equal(commenterOkComment.status, 200);
  assert.equal((await commenterOkComment.json()).applied, 1);

  // Viewer can pull read-only deltas (ops: []), CANNOT push comments or edits or presence
  const viewerPull = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${viewerTok}` },
      body: JSON.stringify({ ops: [], vector_clock: {} }),
    }),
    env
  );
  assert.equal(viewerPull.status, 200);
  assert.equal((await viewerPull.json()).delta.length, 2);

  const viewerBadWrite = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${viewerTok}` },
      body: JSON.stringify({
        ops: [{ op_id: "vw:1", seq: 1, lamport: 13, replica: "vw", kind: 5, target: "thr2", parent: "p1", key: "Eva", payload: "No permitido" }],
      }),
    }),
    env
  );
  assert.equal(viewerBadWrite.status, 403);

  const viewerBadPresence = await worker.fetch(
    new Request(`${base}/presence`, {
      method: "POST",
      headers: { Authorization: `Bearer ${viewerTok}` },
      body: JSON.stringify({ replica_id: "vw", x: 10, y: 10 }),
    }),
    env
  );
  assert.equal(viewerBadPresence.status, 403);

  // CSPRNG default share token & scoped share-link Bearer auth + revocation
  const csprngShare = await worker.fetch(
    new Request(`${base}/share`, {
      method: "POST",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
      body: JSON.stringify({ scope: "comment" }),
    }),
    env
  );
  assert.equal(csprngShare.status, 200);
  const shareToken = (await csprngShare.json()).link.token_id;
  assert.match(shareToken, /^cushare_[0-9a-f]{48}$/);

  const shareCommentOk = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${shareToken}` },
      body: JSON.stringify({
        ops: [{ op_id: "sh:1", seq: 1, lamport: 14, replica: "sh", kind: 5, target: "thr3", parent: "p1", key: "Invitado", payload: "Comentario via link" }],
      }),
    }),
    env
  );
  assert.equal(shareCommentOk.status, 200);

  const shareEditBlocked = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${shareToken}` },
      body: JSON.stringify({
        ops: [{ op_id: "sh:bad", seq: 2, lamport: 15, replica: "sh", kind: 0, target: "p9", parent: "ROOT" }],
      }),
    }),
    env
  );
  assert.equal(shareEditBlocked.status, 403);

  // Weak custom token_id rejected (400)
  const weakShare = await worker.fetch(
    new Request(`${base}/share`, {
      method: "POST",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
      body: JSON.stringify({ token_id: "abc", scope: "view" }),
    }),
    env
  );
  assert.equal(weakShare.status, 400);

  // Revoking ACL member immediately blocks token (401)
  const delMember = await worker.fetch(
    new Request(`${base}/acl/ana_editor`, {
      method: "DELETE",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
    }),
    env
  );
  assert.equal(delMember.status, 200);
  const revokedEditor = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${editorTok}` },
      body: JSON.stringify({ ops: [] }),
    }),
    env
  );
  assert.equal(revokedEditor.status, 401);
});

test("Strict CRDT op validation rejects malformed seq/replica/lamport/kind and orders ops deterministically", async () => {
  const env = createMockEnv();
  const base = "https://cloud.cuadernu.app/api/notebooks/strict_crdt";

  const badCases = [
    { op_id: "bad:seq0", seq: 0, lamport: 1, replica: "r1", kind: 0 },
    { op_id: "bad:norep", seq: 1, lamport: 1, replica: "", kind: 0 },
    { op_id: "bad:lamport", seq: 1, lamport: -5, replica: "r1", kind: 0 },
    { op_id: "bad:kind", seq: 1, lamport: 1, replica: "r1", kind: 99 },
  ];
  for (const badOp of badCases) {
    const r = await worker.fetch(
      new Request(`${base}/sync`, {
        method: "POST",
        body: JSON.stringify({ ops: [badOp] }),
      }),
      env
    );
    assert.equal(r.status, 400);
  }

  // Out-of-order lamport arrival sorts deterministically by (lamport, replica, seq, op_id)
  const rOk = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      body: JSON.stringify({
        ops: [
          { op_id: "b:1", seq: 1, lamport: 50, replica: "b", kind: 0, target: "p2", parent: "ROOT" },
          { op_id: "a:1", seq: 1, lamport: 10, replica: "a", kind: 0, target: "p1", parent: "ROOT" },
        ],
        vector_clock: {},
      }),
    }),
    env
  );
  assert.equal(rOk.status, 200);
  const body = await rOk.json();
  assert.equal(body.delta.length, 2);
  assert.equal(body.delta[0].op_id, "a:1");
  assert.equal(body.delta[1].op_id, "b:1");
});

test("WebSocket Hibernation preserves least-privilege viewer/commenter role, revokes live ACL/share sockets, and handles Object.prototype replica names", async () => {
  const OWNER_SECRET = "hibernation_owner_secret_2026";
  const env = createMockEnv({ API_AUTH_TOKEN: OWNER_SECRET });
  const base = "https://cloud.cuadernu.app/api/notebooks/hiber_room";

  function makeHibernatableSocket() {
    let attachment = null;
    return {
      accepted: false,
      closed: false,
      sent: [],
      accept() { this.accepted = true; },
      send(data) { this.sent.push(JSON.parse(data)); },
      close() { this.closed = true; },
      serializeAttachment(val) { attachment = structuredClone(val); },
      deserializeAttachment() { return attachment ? structuredClone(attachment) : null; },
    };
  }

  // Create viewer member & share link
  const aclResp = await worker.fetch(
    new Request(`${base}/acl`, {
      method: "POST",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
      body: JSON.stringify({ user_id: "viewer_peer", role: "viewer" }),
    }),
    env
  );
  const viewerTok = (await aclResp.json()).access_token;

  const shareResp = await worker.fetch(
    new Request(`${base}/share`, {
      method: "POST",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
      body: JSON.stringify({ scope: "comment" }),
    }),
    env
  );
  const commentShareTok = (await shareResp.json()).link.token_id;

  const roomBefore = env.getRoom("hiber_room");
  const viewerPrincipal = await roomBefore.resolvePrincipal(
    new Request(`${base}/ws`, { headers: { Authorization: `Bearer ${viewerTok}` } }),
    new URL(`${base}/ws`)
  );
  const sharePrincipal = await roomBefore.resolvePrincipal(
    new Request(`${base}/ws`, { headers: { Authorization: `Bearer ${commentShareTok}` } }),
    new URL(`${base}/ws`)
  );

  const wsViewer = makeHibernatableSocket();
  const wsShare = makeHibernatableSocket();
  const wsUnattached = { sent: [], send(d) { this.sent.push(JSON.parse(d)); }, close() { this.closed = true; } };
  roomBefore.attachSocket(wsViewer, viewerPrincipal);
  roomBefore.attachSocket(wsShare, sharePrincipal);

  // Simulate Cloudflare Durable Object WebSocket Hibernation wakeup (new DO instance, empty WeakMap)
  env.evictRoom("hiber_room");
  const roomAfterWake = env.NOTEBOOK_ROOM.get("hiber_room");

  // 1. Hibernated viewer MUST NOT escalate to editor on wakeup
  await roomAfterWake.webSocketMessage(
    wsViewer,
    JSON.stringify({
      type: "sync",
      ops: [{ op_id: "vw:hack", seq: 1, lamport: 1, replica: "vw", kind: 4, target: "o1", parent: "p1", key: "text", payload: "Escalation" }],
    })
  );
  assert.equal(wsViewer.sent.at(-1).ok, false);
  assert.equal(wsViewer.sent.at(-1).error, "insufficient_role");

  // 2. Unattached/unknown socket fails closed instead of defaulting to editor
  await roomAfterWake.webSocketMessage(
    wsUnattached,
    JSON.stringify({ type: "sync", ops: [] })
  );
  assert.equal(wsUnattached.sent.at(-1).ok, false);
  assert.equal(wsUnattached.sent.at(-1).error, "unauthorized");

  // 3. Revoking share link immediately blocks already-open WebSocket
  await worker.fetch(
    new Request(`${base}/share/${commentShareTok}`, {
      method: "DELETE",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
    }),
    env
  );
  await roomAfterWake.webSocketMessage(
    wsShare,
    JSON.stringify({
      type: "sync",
      ops: [{ op_id: "sh:after_revoke", seq: 1, lamport: 2, replica: "sh", kind: 5, target: "c1", parent: "p1", key: "u", payload: "No" }],
    })
  );
  assert.equal(wsShare.sent.at(-1).ok, false);
  assert.equal(wsShare.sent.at(-1).error, "link_revoked_or_missing");

  // 4. Prototype-named replicas ("toString", "constructor") never vanish from deltaSince({})
  const protoSync = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${OWNER_SECRET}` },
      body: JSON.stringify({
        ops: [
          { op_id: "ts:1", seq: 1, lamport: 3, replica: "toString", kind: 0, target: "p_ts", parent: "ROOT" },
          { op_id: "ctor:1", seq: 1, lamport: 4, replica: "constructor", kind: 0, target: "p_ctor", parent: "ROOT" },
        ],
        vector_clock: {},
      }),
    }),
    env
  );
  assert.equal(protoSync.status, 200);
  const protoBody = await protoSync.json();
  assert.equal(protoBody.applied, 2);
  assert.equal(protoBody.delta.length, 2);

  // 5. Oversized Bearer token (>256 chars) is rejected immediately with 401
  const hugeTokenResp = await worker.fetch(
    new Request(`${base}/sync`, {
      method: "POST",
      headers: { Authorization: `Bearer ${"x".repeat(4096)}` },
      body: JSON.stringify({ ops: [] }),
    }),
    env
  );
  assert.equal(hugeTokenResp.status, 401);
});
