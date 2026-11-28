#!/usr/bin/env python3
"""Workspace Hygiene Validator for CalculadorasUnificadas.

Enforces the 8 Permanent Anti-Chaos Rules documented in AGENTS.md:
  1. Root allowlist (zero stray files/folders in repo root).
  2. Zero forbidden backup/build/temp files (*.bak*, *.obj, *.pdb, *.tlog, *.exe, *.dll, etc.)
     tracked in Git or present outside build/ and private_local/.
  3. Single Source of Truth for native C++ cores (exact count = 1 for each core anchor file).
  4. git check-ignore verification on private_local/ and build/.
  5. Zero stray build-* / out_test / .agents directories inside the repo.
  6. Anti-fake rules 10-20 of AGENTS.md: approved matrix rows need a verification sheet with two
     distinct screenshots, a reviewer other than the author and no code in the same commit; no new
     made-up default data in command code; honest commit messages; zone reservations between agents.

Usage:
  python tools/check_workspace_hygiene.py                        # full workspace check
  python tools/check_workspace_hygiene.py --staged               # pre-commit: staged files + root
  python tools/check_workspace_hygiene.py --commit-msg <file>    # commit-msg hook (rules 17, 19)
  python tools/check_workspace_hygiene.py --generar-base-valores # owner only: rule-13 debt list
"""

from __future__ import annotations

import argparse
import csv
import fnmatch
import hashlib
import io
import json
import os
import pathlib
import re
import subprocess
import sys
import time
from collections import Counter

ROOT = pathlib.Path(__file__).resolve().parent.parent

ALLOWED_ROOT_FILES = {
    "README.md",
    "AGENTS.md",
    "LICENSE",
    "THIRD_PARTY_NOTICES.md",
    ".gitignore",
    ".gitattributes",
    ".editorconfig",
    "CMakeLists.txt",
}

ALLOWED_ROOT_DIRS = {
    ".git",
    ".github",
    ".githooks",
    "core",
    "studio",
    "academic",
    "ui_glass",
    "apps",
    "assets",
    "docs",
    "tests",
    "tools",
    "private_local",
    "build",
    # Course material (exam PDFs, personal documents) kept in the root on purpose by the
    # owner. It must stay git-ignored: see the ignore check below.
    "Fisica_III",
    "Física II",
    "Cálculo y Álgebra Lineal",
    "Circuitos eléctricos en Corriente Continua",
}

FORBIDDEN_PATTERNS = [
    "*.bak",
    "*.bak_*",
    "*.orig",
    "*.obj",
    "*.pdb",
    "*.ilk",
    "*.tlog",
    "*.exe",
    "*.dll",
    "*.apk",
    "*.ipa",
    "dma_frame_*.raw",
    "vram*.bmp",
]

FORBIDDEN_DIRS = {
    "build-verify",
    "build-native-x64",
    "build-win32",
    "build-probe32",
    "build-studio-x64",
    "build-cuadernu-codex",
    "build-cuadernu-portable-codex",
    "out_test",
    ".agents",
}

SKIP_WALK_DIRS = {
    ".git",
    "build",
    "private_local",
    ".dart_tool",
    ".gradle",
    "node_modules",
    "__pycache__",
}

# Single Source of Truth anchors: each must exist at most ONCE (and ideally exactly ONCE)
UNIQUE_CORE_ANCHORS = {
    "cg50_native_core.cpp": "core/casio_cg50/cg50_native_core.cpp",
    "casio_cw2.cpp": "core/casio_cw2/src/casio_cw2.cpp",
    "calcemu.cpp": "core/casio_nx/src/calcemu.cpp",
    "casio_ffi.cpp": "core/casio_ffi/casio_ffi.cpp",
}


def run_git(args: list[str]) -> tuple[int, str]:
    r = subprocess.run(
        ["git", "-C", str(ROOT)] + args,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    return r.returncode, r.stdout.strip()


def matches_forbidden(name: str) -> bool:
    low = name.lower()
    return any(fnmatch.fnmatch(low, pat.lower()) for pat in FORBIDDEN_PATTERNS)


# =============================================================================================
# Anti-fake rules 10-20 (owner decision 2026-11-28, AGENTS.md). An approved matrix row needs a
# verification sheet with two distinct screenshots of that function, an author different from
# the reviewer and no code changes in the same commit; review is asynchronous and never blocks
# work. Command code may not gain new made-up default data. Commit messages state what was and was not
# verified. Zone reservations keep two agents from editing the same files.
# =============================================================================================
MATRIX_REL = "docs/matriz/matriz_987.csv"
FICHAS_REL = "docs/verificaciones"
FICHA_SECTIONS = ("## Escenario", "## Datos", "## Resultado esperado", "## Resultado obtenido",
                  "## Capturas", "## Revisión")
STATE_COLUMNS = ("estado_implementacion", "verificacion_independiente", "revisor_independiente",
                 "fecha_verificacion")
CODE_PREFIXES = ("studio/", "apps/", "core/", "academic/", "ui_glass/", "tools/", "tests/")
PROTECTED_PATHS = ("AGENTS.md", "tools/check_workspace_hygiene.py", "tools/zonas.py", ".githooks/",
                   "tools/reglas/")
CAPTURE_RE = re.compile(
    r"(build/studio-x64/capturas/[^;\s,|)\]]+\.png"
    r"|https://github\.com/[^\s;,|]+/actions/runs/\d+\s*::\s*[^\s;,|)\]]+\.png)",
    re.IGNORECASE,
)
DEFAULTS_BASELINE_REL = "tools/reglas/valores_por_defecto_base.txt"
DEFAULT_SCAN_PREFIXES = ("studio/app_core/", "studio/app/", "studio/mcp/")
DEFAULT_SCAN_SUFFIXES = (".cpp", ".hpp", ".h")
DEFAULT_VALUE_RE = re.compile(r'args\.value\(\s*"([A-Za-z0-9_]+)"\s*,\s*"((?:[^"\\\n]|\\.){3,})"\s*\)')
SYNTHETIC_RE = re.compile(r"\bMakeSynthetic[A-Za-z0-9_]*\s*\(")
ZONE_FILE_NAME = "cuadernu_zonas.json"
VERIFIED_LINE_RE = re.compile(r"^\s*(Verificado|Verificaci[oó]n)\s*:", re.M | re.I)
NOT_VERIFIED_LINE_RE = re.compile(r"^\s*Sin verificar\s*:", re.M | re.I)
OWNER_AUTH_LINE_RE = re.compile(r"^\s*Autorizado-por-due(?:n|ñ)o\s*:\s*\S.{4,}", re.M | re.I)
REVIEWED_BY_LINE_RE = re.compile(r"^\s*Revisado-por\s*:\s*(\S.*?)\s*$", re.M | re.I)
CLAIM_RE = re.compile(
    r"\b(complet\w*|cierra|cerrad\w*|terminad\w*|finish\w*)\b\W+(?:\w+\W+){0,3}?(fase|phase)\b"
    r"|\b(fase|phase)\s*[\d.\-–y, ]*\d\s*(complet\w*|cerrad\w*|terminad\w*|done|finished)\b"
    r"|\b\d{1,3}\s*/\s*987\b",
    re.IGNORECASE,
)


def is_approved_row(row: dict) -> bool:
    return ((row.get("estado_implementacion") or "").strip() == "Implementado completamente"
            or (row.get("verificacion_independiente") or "").strip() == "Verificado por otro agente")


def read_matrix_rows(text: str | None) -> list[dict]:
    return list(csv.DictReader(io.StringIO(text or "", newline="")))


def person_key(s: str) -> str:
    return re.sub(r"[^a-z0-9]", "", (s or "").lower())


def is_protected(rel: str) -> bool:
    return any(rel == p or (p.endswith("/") and rel.startswith(p)) for p in PROTECTED_PATHS)


def approved_rows_violations(matrix_text: str | None, read_text, check_files: bool) -> list[str]:
    """Rules 10-12 for every approved row. read_text(rel_path) returns a file's text or None."""
    errors: list[str] = []
    no_sheet: list[str] = []
    no_cite: list[str] = []
    few_caps: list[str] = []
    bad_people: list[str] = []
    owner_of_image: dict[str, str] = {}
    for row in read_matrix_rows(matrix_text):
        if not is_approved_row(row):
            continue
        rid = (row.get("id") or "?").strip()
        resp = person_key(row.get("responsable_implementacion") or "")
        rev = person_key(row.get("revisor_independiente") or "")
        if not resp or not rev or resp == rev or resp in rev or not (row.get("fecha_verificacion") or "").strip():
            bad_people.append(rid)
        sheet_rel = f"{FICHAS_REL}/{rid}.md"
        if sheet_rel not in (row.get("evidencia_pruebas") or "").replace("\\", "/"):
            no_cite.append(rid)
        sheet = read_text(sheet_rel)
        if sheet is None or any(sec not in sheet for sec in FICHA_SECTIONS):
            no_sheet.append(rid)
            continue
        refs = list(dict.fromkeys(m.replace("\\", "/") for m in CAPTURE_RE.findall(sheet.replace("\\", "/"))))
        if len(refs) < 2:
            few_caps.append(rid)
        for ref in refs:
            low = ref.lower()
            key = None
            if low.startswith("build/"):
                if f"/capturas/{rid.lower()}/" not in low:
                    errors.append(f"[CAPTURA_DE_OTRA_FILA] {rid}: {ref} no está en la carpeta de la fila (regla 12)")
                    continue
                if check_files:
                    path = ROOT / ref
                    if not path.is_file():
                        errors.append(f"[CAPTURA_INEXISTENTE] {rid}: {ref} no existe (regla 12)")
                        continue
                    key = "sha256:" + hashlib.sha256(path.read_bytes()).hexdigest()
            else:
                key = "url:" + re.sub(r"\s+", "", low)
            if key:
                first = owner_of_image.setdefault(key, rid)
                if first != rid:
                    errors.append(f"[CAPTURA_REPETIDA] {rid} usa la misma captura que {first}: {ref} (regla 12)")

    def summary(code: str, ids: list[str], what: str) -> None:
        if ids:
            more = " ..." if len(ids) > 12 else ""
            errors.append(f"[{code}] {len(ids)} fila(s) aprobada(s) {what}: {', '.join(ids[:12])}{more}")

    summary("SIN_FICHA", no_sheet, f"sin ficha completa en {FICHAS_REL}/<ID>.md (reglas 10 y 12)")
    summary("FICHA_NO_CITADA", no_cite, "cuya columna 'evidencia_pruebas' no cita su ficha (regla 12)")
    summary("POCAS_CAPTURAS", few_caps, "con menos de dos capturas distintas (regla 12)")
    summary("SIN_REVISOR_INDEPENDIENTE", bad_people, "sin revisor distinto del autor o sin fecha (regla 11)")
    return errors


def matrix_state_changes(old_text: str | None, new_text: str | None) -> list[str]:
    """IDs whose state columns differ between two versions of the matrix (rule 11)."""
    def states(text):
        return {(r.get("id") or "").strip(): tuple((r.get(c) or "").strip() for c in STATE_COLUMNS)
                for r in read_matrix_rows(text)}
    old, new = states(old_text), states(new_text)
    return [rid for rid, st in new.items() if old.get(rid) != st]


def is_content_like(literal: str) -> bool:
    """Made-up content (sentences, dates, codes, links, formulas), not a mode selector such as
    "summarize" or "es-CR"."""
    return bool(re.search(r"\s|\\n|://|\d|[=<>+*/^$#:;,()\[\]{}]", literal))


def default_value_entries(rel: str, text: str) -> Counter:
    entries: Counter = Counter()
    for m in DEFAULT_VALUE_RE.finditer(text):
        if is_content_like(m.group(2)):
            entries[f"{rel}|{m.group(1)}|{m.group(2)}"] += 1
    synthetic = len(SYNTHETIC_RE.findall(text))
    if synthetic:
        entries[f"{rel}|<imagen sintetica>|"] += synthetic
    return entries


def load_defaults_baseline() -> Counter | None:
    path = ROOT / DEFAULTS_BASELINE_REL
    if not path.is_file():
        return None
    baseline: Counter = Counter()
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        count, _, entry = line.partition("\t")
        if count.isdigit():
            baseline[entry] = int(count)
    return baseline


def defaults_violations(files: dict[str, str], baseline: Counter) -> list[str]:
    """Rule 13: command code may not gain new default values with made-up content."""
    errors: list[str] = []
    for rel, text in sorted(files.items()):
        for entry, count in default_value_entries(rel, text).items():
            if count > baseline.get(entry, 0):
                _, key, literal = entry.split("|", 2)
                shown = f"{key} = «{literal[:60]}»" if literal else key
                errors.append(f"[DATO_INVENTADO] {rel}: valor por defecto con contenido nuevo {shown} (regla 13)")
    return errors


def is_default_scan_path(rel: str) -> bool:
    return rel.startswith(DEFAULT_SCAN_PREFIXES) and rel.endswith(DEFAULT_SCAN_SUFFIXES)


def generate_defaults_baseline() -> int:
    """Writes the rule-13 debt list from the committed code (HEAD). Owner-authorized use only."""
    rc, listed = run_git(["-c", "core.quotePath=false", "ls-tree", "-r", "--name-only", "HEAD", "--",
                          *DEFAULT_SCAN_PREFIXES])
    total: Counter = Counter()
    for rel in listed.splitlines() if rc == 0 else []:
        if not is_default_scan_path(rel):
            continue
        blob = subprocess.run(["git", "-C", str(ROOT), "show", f"HEAD:{rel}"], capture_output=True)
        if blob.returncode == 0:
            total.update(default_value_entries(rel, blob.stdout.decode("utf-8", errors="replace")))
    out = ["# Deuda de la regla 13 de AGENTS.md: valores por defecto con contenido que ya existían.",
           "# Generado desde HEAD con --generar-base-valores. Esta lista solo puede achicarse.",
           "# Formato: cantidad<TAB>archivo|argumento|valor"]
    out += [f"{n}\t{entry}" for entry, n in sorted(total.items())]
    path = ROOT / DEFAULTS_BASELINE_REL
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    return sum(total.values())


def zones_file() -> pathlib.Path | None:
    rc, gitdir = run_git(["rev-parse", "--git-common-dir"])
    if rc != 0 or not gitdir:
        return None
    path = pathlib.Path(gitdir)
    return (path if path.is_absolute() else ROOT / path) / ZONE_FILE_NAME


def zone_violations(paths: list[str]) -> list[str]:
    """Rule 20: files inside a zone reserved by another agent cannot be committed."""
    zf = zones_file()
    if not zf or not zf.is_file():
        return []
    try:
        zones = json.loads(zf.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return [f"[ZONAS_ILEGIBLE] {zf} no se puede leer; arréglalo con tools/zonas.py (regla 20)"]
    me = person_key(os.environ.get("CUADERNU_AGENTE", ""))
    now = time.time()
    errors: list[str] = []
    for zone, info in sorted(zones.items()):
        if not isinstance(info, dict) or float(info.get("vence", 0)) < now:
            continue
        owner = str(info.get("agente", ""))
        if me and person_key(owner) == me:
            continue
        prefix = zone.rstrip("/") + "/"
        hits = [p for p in paths if p == zone.rstrip("/") or p.startswith(prefix)]
        if hits:
            until = time.strftime("%d-%m %H:%M", time.localtime(float(info["vence"])))
            more = f" y {len(hits) - 1} más" if len(hits) > 1 else ""
            errors.append(f"[ZONA_RESERVADA] {hits[0]}{more}: la zona {zone} la reservó {owner} hasta {until}. "
                          f"No la toques, o pídele que la libere (regla 20).")
    return errors


def commit_message_violations(message: str, staged: list[str], matrix_states_changed: bool,
                              authors_of_changed_rows: set[str] | None = None) -> list[str]:
    """Rules 11, 17 and 19, checked by .githooks/commit-msg. Matrix states may change with the
    owner's authorization or with a cross-review line naming a reviewer who did not write them."""
    text = "\n".join(line for line in message.splitlines() if not line.startswith("#"))
    errors: list[str] = []
    if any(p.startswith(CODE_PREFIXES) for p in staged) and not (
            VERIFIED_LINE_RE.search(text) and NOT_VERIFIED_LINE_RE.search(text)):
        errors.append("[MENSAJE_SIN_VERIFICACION] el commit toca código: el mensaje necesita una línea "
                      "«Verificado:» y otra «Sin verificar:» (regla 17)")
    claim = CLAIM_RE.search(text)
    if claim:
        errors.append(f"[ANUNCIO_PROHIBIDO] «{claim.group(0)}»: las fases completas y las cifras de la matriz "
                      f"las anuncia solo el dueño (regla 17)")
    owner_ok = bool(OWNER_AUTH_LINE_RE.search(text))
    protected = [p for p in staged if is_protected(p)]
    if protected and not owner_ok:
        errors.append(f"[SIN_AUTORIZACION_DEL_DUENO] cambia {', '.join(protected[:4])}: el mensaje necesita "
                      f"«Autorizado-por-dueno: <palabras del dueño y fecha>» (regla 19)")
    if matrix_states_changed and not owner_ok:
        reviewed = REVIEWED_BY_LINE_RE.search(text)
        if not reviewed:
            errors.append(f"[SIN_REVISOR] cambia el estado de filas de {MATRIX_REL}: el mensaje necesita "
                          f"«Revisado-por: <revisor>» o «Autorizado-por-dueno: …» (reglas 11 y 19)")
        else:
            reviewer = person_key(reviewed.group(1))
            authors = {person_key(a) for a in (authors_of_changed_rows or set()) if person_key(a)}
            if not reviewer or any(a == reviewer or a in reviewer for a in authors):
                errors.append(f"[AUTOAPROBACION] {reviewed.group(1)} aprueba filas que programó él mismo: "
                              f"la revisión la hace otro agente o el dueño (regla 11)")
    return errors


# Private words gate (owner decision 2026-11-27). The word list lives only on the owner's PC,
# inside private_local/ (git-ignored), so this check never publishes the words it looks for.
# Format: one regex per line; "permitir:<regex>" marks allowed matches (platform names);
# "omitir:<prefix>" skips third-party paths. Without the file (CI, clones) the gate is skipped.
PRIVATE_WORDS_FILE = ROOT / "private_local" / "palabras_privadas.txt"


def load_private_words():
    if not PRIVATE_WORDS_FILE.is_file():
        return None
    banned, allowed, skipped = [], [], []
    for raw in PRIVATE_WORDS_FILE.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("permitir:"):
            allowed.append(re.compile(line[len("permitir:"):].strip()))
        elif line.startswith("omitir:"):
            skipped.append(line[len("omitir:"):].strip())
        else:
            banned.append(re.compile(line))
    return banned, allowed, tuple(skipped)


def private_word_hits(rel: str, data: bytes, banned, allowed) -> list[str]:
    hits: list[str] = []
    texts = [rel]
    if b"\0" in data[:8000]:
        # Binary: also look at UTF-16 strings (font name tables) by dropping the NUL bytes.
        texts.append(data.replace(b"\0", b"").decode("latin-1"))
    else:
        texts.append(data.decode("utf-8", errors="replace"))
    for idx, text in enumerate(texts):
        for rx in banned:
            for m in rx.finditer(text):
                ok = any(a.start() <= m.start() and m.end() <= a.end()
                         for al in allowed
                         for a in al.finditer(text, max(0, m.start() - 80), min(len(text), m.end() + 80)))
                if not ok:
                    where = "path" if idx == 0 else f"line {text.count(chr(10), 0, m.start()) + 1}"
                    hits.append(f"[PRIVATE_WORD] {rel} ({where})")
                    break
    return hits


def read_index_text(rel: str) -> str | None:
    """File content as it will be committed (Git index), or None if it is not tracked."""
    blob = subprocess.run(["git", "-C", str(ROOT), "cat-file", "blob", f":{rel}"], capture_output=True)
    return blob.stdout.decode("utf-8-sig", errors="replace") if blob.returncode == 0 else None


def read_head_text(rel: str) -> str | None:
    blob = subprocess.run(["git", "-C", str(ROOT), "show", f"HEAD:{rel}"], capture_output=True)
    return blob.stdout.decode("utf-8-sig", errors="replace") if blob.returncode == 0 else None


def read_disk_text(rel: str) -> str | None:
    path = ROOT / rel
    return path.read_text(encoding="utf-8-sig", errors="replace") if path.is_file() else None


def staged_paths() -> list[str]:
    rc, out = run_git(["-c", "core.quotePath=false", "diff", "--cached", "--name-only"])
    return [line for line in out.splitlines() if line] if rc == 0 else []


def check_commit_message(message_path: str) -> int:
    try:
        message = pathlib.Path(message_path).read_text(encoding="utf-8", errors="replace")
    except OSError as exc:
        print(f"COMMIT MESSAGE CHECK FAILED: no se pudo leer el mensaje ({exc})")
        return 1
    staged = staged_paths()
    changed: list[str] = []
    authors: set[str] = set()
    if MATRIX_REL in staged:
        new_text = read_index_text(MATRIX_REL)
        changed = matrix_state_changes(read_head_text(MATRIX_REL), new_text)
        wanted = set(changed)
        authors = {(r.get("responsable_implementacion") or "") for r in read_matrix_rows(new_text)
                   if (r.get("id") or "").strip() in wanted and is_approved_row(r)}
    errors = commit_message_violations(message, staged, bool(changed), authors)
    if errors:
        print(f"COMMIT MESSAGE CHECK FAILED ({len(errors)} violation(s)):")
        for e in errors:
            print("  -", e)
        return 1
    print("COMMIT MESSAGE CHECK PASSED.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--staged", action="store_true", help="Check staged Git paths + root rules")
    ap.add_argument("--commit-msg", metavar="FILE", help="Check a commit message (commit-msg hook)")
    ap.add_argument("--generar-base-valores", action="store_true",
                    help="Owner only: write the rule-13 debt list from HEAD")
    args = ap.parse_args()

    if args.commit_msg:
        return check_commit_message(args.commit_msg)
    if args.generar_base_valores:
        n = generate_defaults_baseline()
        print(f"Escrito {DEFAULTS_BASELINE_REL}: {n} valores por defecto con contenido (deuda de la regla 13).")
        return 0

    errors: list[str] = []
    in_ci = bool(os.environ.get("GITHUB_ACTIONS") or os.environ.get("CI"))

    # 1. Root allowlist check
    for entry in sorted(ROOT.iterdir(), key=lambda p: p.name.lower()):
        if entry.is_dir():
            if entry.name not in ALLOWED_ROOT_DIRS:
                errors.append(f"[ROOT_DIR_DISALLOWED] Unexpected root directory: {entry.name}/")
        else:
            if entry.name not in ALLOWED_ROOT_FILES:
                errors.append(f"[ROOT_FILE_DISALLOWED] Unexpected loose file in root: {entry.name}")

    # 2. git check-ignore verification on private_local/ and build/
    for ign in ("private_local/test.bin", "build/test.obj", "Fisica_III/test.pdf", "Física II/test.pdf",
                "Cálculo y Álgebra Lineal/test.pdf", "Circuitos eléctricos en Corriente Continua/test.pdf"):
        rc, _ = run_git(["check-ignore", "-q", ign])
        if rc != 0:
            errors.append(f"[IGNORE_MISSING] Git does NOT ignore '{ign}' (check .gitignore)")

    # 2b. Single branch policy (owner decision 2026-11-27): only `main` may exist locally.
    # Skipped in CI, where the checkout itself may create other refs.
    if not os.environ.get("GITHUB_ACTIONS") and not os.environ.get("CI"):
        rc, heads = run_git(["for-each-ref", "--format=%(refname:short)", "refs/heads"])
        if rc == 0:
            extra = [h for h in heads.splitlines() if h and h != "main"]
            if extra:
                errors.append(
                    "[BRANCH_DISALLOWED] Solo se permite la rama main (AGENTS.md, regla 7); "
                    f"sobran: {', '.join(extra)}"
                )
        # 2c. Single working tree: no git worktrees (owner decision 2026-11-27).
        if (ROOT / ".git").is_file():
            errors.append(
                "[WORKTREE_DISALLOWED] Esta carpeta es un worktree; solo se trabaja en "
                "D:\\Proyectos\\CalculadorasUnificadas (AGENTS.md, regla 7)"
            )
        rc, wt = run_git(["worktree", "list", "--porcelain"])
        if rc == 0:
            trees = [ln[len("worktree "):] for ln in wt.splitlines() if ln.startswith("worktree ")]
            if len(trees) > 1:
                errors.append(
                    "[WORKTREE_DISALLOWED] Solo se permite un arbol de trabajo (AGENTS.md, regla 7); "
                    f"sobran: {', '.join(trees[1:])}"
                )

    # 3. Check Git staged or tracked files for forbidden artifacts
    git_cmd = ["diff", "--cached", "--name-only"] if args.staged else ["ls-files"]
    rc, listed = run_git(git_cmd)
    if rc == 0:
        for rel in listed.splitlines():
            if not rel:
                continue
            parts = pathlib.PurePosixPath(rel).parts
            if parts and parts[0] in ("private_local", "build"):
                errors.append(f"[PRIVATE_OR_BUILD_TRACKED] '{rel}' must NEVER be tracked in Git")
            if matches_forbidden(parts[-1]):
                errors.append(f"[FORBIDDEN_TRACKED] Forbidden file tracked/staged in Git: {rel}")

    # 3b. Private words gate on everything that Git tracks or is about to commit.
    # -z + core.quotePath=false: paths with accents are not quoted (they used to be skipped).
    # With --staged the staged blob is checked (what will really be committed), not the disk.
    words = load_private_words()
    if words is not None:
        banned, allowed, skipped = words
        listing = subprocess.run(
            ["git", "-C", str(ROOT), "-c", "core.quotePath=false"]
            + (["diff", "--cached", "--name-only", "-z", "--diff-filter=ACMR"] if args.staged
               else ["ls-files", "-z"]),
            capture_output=True,
        )
        if listing.returncode == 0:
            for rel in listing.stdout.decode("utf-8", errors="replace").split("\0"):
                if not rel or rel.startswith(skipped):
                    continue
                if args.staged:
                    blob = subprocess.run(["git", "-C", str(ROOT), "cat-file", "blob", f":{rel}"],
                                          capture_output=True)
                    if blob.returncode == 0:
                        errors.extend(private_word_hits(rel, blob.stdout, banned, allowed))
                else:
                    f = ROOT / rel
                    if f.is_file():
                        errors.extend(private_word_hits(rel, f.read_bytes(), banned, allowed))

    # 3c. Anti-fake rules 10-20 (AGENTS.md). With --staged: what is about to be committed.
    # Without it: the working tree.
    baseline = load_defaults_baseline()
    if baseline is None:
        errors.append(f"[BASE_REGLA_13_FALTA] falta {DEFAULTS_BASELINE_REL} (regla 13)")
    if args.staged:
        staged = staged_paths()
        if MATRIX_REL in staged:
            errors.extend(approved_rows_violations(read_index_text(MATRIX_REL), read_index_text,
                                                   check_files=not in_ci))
            if any(p.startswith(CODE_PREFIXES) for p in staged):
                changed = matrix_state_changes(read_head_text(MATRIX_REL), read_index_text(MATRIX_REL))
                if changed:
                    more = " ..." if len(changed) > 8 else ""
                    errors.append(f"[MEZCLA_CODIGO_Y_MATRIZ] el commit cambia código y el estado de "
                                  f"{len(changed)} fila(s) ({', '.join(changed[:8])}{more}); van en commits "
                                  f"separados y el estado lo cambia el dueño o su revisor (regla 11)")
        if baseline is not None:
            files = {p: read_index_text(p) for p in staged if is_default_scan_path(p)}
            errors.extend(defaults_violations({k: v for k, v in files.items() if v is not None}, baseline))
        errors.extend(zone_violations(staged))
    else:
        errors.extend(approved_rows_violations(read_disk_text(MATRIX_REL), read_disk_text,
                                               check_files=not in_ci))
        if baseline is not None:
            rc_t, tracked = run_git(["-c", "core.quotePath=false", "ls-files", "--", *DEFAULT_SCAN_PREFIXES])
            rc_u, untracked = run_git(["-c", "core.quotePath=false", "ls-files", "--others", "--exclude-standard",
                                       "--", *DEFAULT_SCAN_PREFIXES])
            names = set((tracked.splitlines() if rc_t == 0 else []) + (untracked.splitlines() if rc_u == 0 else []))
            files = {p: read_disk_text(p) for p in names if is_default_scan_path(p)}
            errors.extend(defaults_violations({k: v for k, v in files.items() if v is not None}, baseline))

    # 4. Full workspace walk (when not --staged)
    if not args.staged:
        anchor_hits: dict[str, list[str]] = {k: [] for k in UNIQUE_CORE_ANCHORS}
        for cur, dirs, files in os.walk(ROOT):
            rel_dir = os.path.relpath(cur, ROOT).replace("\\", "/")
            # Flag forbidden directories and prune ignored trees
            kept_dirs = []
            for d in dirs:
                if d in FORBIDDEN_DIRS:
                    bad = f"{rel_dir}/{d}" if rel_dir != "." else d
                    errors.append(f"[FORBIDDEN_DIR] Stray build/scratch directory outside build/: {bad}")
                    continue
                if d in SKIP_WALK_DIRS:
                    continue
                if rel_dir.startswith("apps/android/build") or rel_dir.startswith("apps/flutter/build"):
                    continue
                kept_dirs.append(d)
            dirs[:] = kept_dirs

            for f in files:
                rel_file = f"{rel_dir}/{f}" if rel_dir != "." else f
                if f in anchor_hits:
                    anchor_hits[f].append(rel_file)
                if matches_forbidden(f):
                    # Allow expected Flutter/Gradle outputs only under apps/*/build/ (already skipped)
                    errors.append(f"[FORBIDDEN_FILE] Forbidden backup/binary file in tree: {rel_file}")

        for fname, expected_rel in UNIQUE_CORE_ANCHORS.items():
            hits = anchor_hits[fname]
            if hits != [expected_rel]:
                errors.append(
                    f"[DUPLICATE_OR_MISSING_CORE] '{fname}' expected ONLY at '{expected_rel}', found: {hits}"
                )

    if errors:
        print(f"HYGIENE CHECK FAILED ({len(errors)} violation(s)):")
        for e in errors[:60]:
            print("  -", e)
        if len(errors) > 60:
            print(f"  ... +{len(errors) - 60} more")
        return 1

    print("HYGIENE CHECK PASSED (0 violations).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
