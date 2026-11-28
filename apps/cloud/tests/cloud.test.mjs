import test from "node:test";
import assert from "node:assert/strict";
import worker, { NotebookRoomDO } from "../src/index.mjs";

function createMockEnv() {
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
    evictRoom(id) {
      rooms.delete(id);
    },
    NOTEBOOK_ROOM: {
      idFromName(name) {
        return name;
      },
      get(id) {
        if (!rooms.has(id)) rooms.set(id, new NotebookRoomDO({ storage: makeStorage(id) }, {}));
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
