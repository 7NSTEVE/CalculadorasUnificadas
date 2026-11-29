// CuadernU Cloud Cloudflare Worker Entrypoint (Phase 3.10)
import { NotebookRoomDO } from "./notebook_do.mjs";
import { escapeHtml, renderPublicNotebookHtml } from "./public_viewer.mjs";

export { NotebookRoomDO };

export default {
  async fetch(request, env) {
    const url = new URL(request.url);

    if (url.pathname === "/health") {
      return Response.json({ ok: true, service: "cuadernu-cloud", version: "1.0.0" });
    }

    // Route /api/notebooks/:id/* -> Durable Object room
    const nbMatch = url.pathname.match(/^\/api\/notebooks\/([a-zA-Z0-9_-]+)\/(.+)$/);
    if (nbMatch) {
      const notebookId = nbMatch[1];
      const subPath = nbMatch[2];
      const stubId = env.NOTEBOOK_ROOM.idFromName(notebookId);
      const stub = env.NOTEBOOK_ROOM.get(stubId);
      const forwardUrl = new URL(request.url);
      forwardUrl.pathname = "/" + subPath;
      return stub.fetch(new Request(forwardUrl.toString(), request));
    }

    // Public read-only viewer: GET /view/:notebookId/:tokenId
    const viewMatch = url.pathname.match(/^\/view\/([a-zA-Z0-9_-]+)\/([a-zA-Z0-9_-]+)$/);
    if (request.method === "GET" && viewMatch) {
      const [, notebookId, tokenId] = viewMatch;
      const stubId = env.NOTEBOOK_ROOM.idFromName(notebookId);
      const stub = env.NOTEBOOK_ROOM.get(stubId);
      const doResp = await stub.fetch(new Request(`https://do.internal/public/${tokenId}`));
      if (!doResp.ok) {
        const err = await doResp.json();
        return new Response(
          `<!doctype html><html lang="es"><meta charset="utf-8"><body><p>Acceso denegado: ${escapeHtml(err.error)}</p></body></html>`,
          { status: doResp.status, headers: { "content-type": "text/html; charset=utf-8" } }
        );
      }
      const data = await doResp.json();
      return new Response(renderPublicNotebookHtml(data), {
        status: 200,
        headers: {
          "content-type": "text/html; charset=utf-8",
          "content-security-policy": "default-src 'none'; style-src 'unsafe-inline';",
          "x-content-type-options": "nosniff",
        },
      });
    }

    return Response.json({ ok: false, error: "route_not_found" }, { status: 404 });
  },
};
