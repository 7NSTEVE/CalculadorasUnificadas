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
