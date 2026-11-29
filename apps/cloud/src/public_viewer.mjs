// Read-only Public Web Viewer (Server-side exception documented in Master Plan v1.1).
// Lives strictly on the Cloudflare Worker server — NEVER embedded in the desktop or iPad app.

export function escapeHtml(text) {
  return String(text || "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
}

export function renderPublicNotebookHtml({ title, scope, ops }) {
  const safeTitle = escapeHtml(title || "CuadernU");
  const pages = [];
  const texts = [];
  for (const op of ops || []) {
    if (op.kind === 0 && op.target) pages.push(op.target);
    if (op.kind === 4 && op.key === "text" && op.payload) texts.push(op.payload);
  }

  const contentBlocks = texts.length > 0
    ? texts.map((t) => `<article class="card"><p>${escapeHtml(t)}</p></article>`).join("\n")
    : `<article class="card"><p>Cuaderno compartido (${pages.length} pagina(s) registradas).</p></article>`;

  return `<!doctype html>
<html lang="es">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width,initial-scale=1" />
  <title>${safeTitle} — CuadernU</title>
  <style>
    :root { color-scheme: light; }
    body { margin: 0; font-family: system-ui, "Segoe UI", sans-serif; background: #F7F7F5; color: #1C1C1E; }
    header { padding: 16px 24px; background: #FFFFFF; border-bottom: 1px solid #E5E5EA; display: flex; justify-content: space-between; align-items: center; }
    main { max-width: 820px; margin: 28px auto; padding: 0 20px; }
    .badge { font-size: 12px; padding: 4px 10px; border-radius: 999px; background: #EEF2FF; color: #1D4ED8; }
    .card { background: #FFFFFF; border: 1px solid #E5E5EA; border-radius: 12px; padding: 18px 20px; margin-bottom: 14px; line-height: 1.55; }
  </style>
</head>
<body>
  <header>
    <strong>${safeTitle}</strong>
    <span class="badge">Vista compartida (${escapeHtml(scope || "view")})</span>
  </header>
  <main>
    ${contentBlocks}
  </main>
</body>
</html>`;
}
