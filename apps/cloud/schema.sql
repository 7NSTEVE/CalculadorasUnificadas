-- CuadernU Cloud D1 Schema (Phase 3.10)
CREATE TABLE IF NOT EXISTS users (
    user_id TEXT PRIMARY KEY,
    email TEXT UNIQUE NOT NULL,
    display_name TEXT NOT NULL,
    provider TEXT NOT NULL, -- oauth/oidc/passkey provider id
    created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS notebooks (
    notebook_id TEXT PRIMARY KEY,
    owner_user_id TEXT NOT NULL,
    title TEXT NOT NULL,
    e2ee_enabled INTEGER NOT NULL DEFAULT 0,
    updated_at INTEGER NOT NULL,
    FOREIGN KEY (owner_user_id) REFERENCES users(user_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS notebook_acl (
    notebook_id TEXT NOT NULL,
    user_id TEXT NOT NULL,
    role TEXT NOT NULL, -- 'viewer', 'commenter', 'editor', 'owner'
    PRIMARY KEY (notebook_id, user_id),
    FOREIGN KEY (notebook_id) REFERENCES notebooks(notebook_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS share_links (
    token_id TEXT PRIMARY KEY,
    notebook_id TEXT NOT NULL,
    scope TEXT NOT NULL, -- 'view', 'comment', 'edit'
    expires_at INTEGER NOT NULL DEFAULT 0,
    revoked INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    FOREIGN KEY (notebook_id) REFERENCES notebooks(notebook_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS blob_objects (
    sha256 TEXT PRIMARY KEY,
    notebook_id TEXT NOT NULL,
    size_bytes INTEGER NOT NULL,
    mime_type TEXT NOT NULL,
    encrypted INTEGER NOT NULL DEFAULT 0,
    uploaded_at INTEGER NOT NULL
);
