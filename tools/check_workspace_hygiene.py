#!/usr/bin/env python3
"""Workspace Hygiene Validator for CalculadorasUnificadas.

Enforces the 8 Permanent Anti-Chaos Rules documented in AGENTS.md:
  1. Root allowlist (zero stray files/folders in repo root).
  2. Zero forbidden backup/build/temp files (*.bak*, *.obj, *.pdb, *.tlog, *.exe, *.dll, etc.)
     tracked in Git or present outside build/ and private_local/.
  3. Single Source of Truth for native C++ cores (exact count = 1 for each core anchor file).
  4. git check-ignore verification on private_local/ and build/.
  5. Zero stray build-* / out_test / .agents directories inside the repo.
  6. No matrix row marked implemented or verified without screenshots (AGENTS.md, rule 10).

Usage:
  python tools/check_workspace_hygiene.py            # full workspace check
  python tools/check_workspace_hygiene.py --staged   # pre-commit check on staged files + root
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import pathlib
import re
import subprocess
import sys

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


# Visual evidence gate (owner decision 2026-11-28, AGENTS.md rule 10): no matrix row may claim
# "Implementado completamente" or "Verificado por otro agente" without screenshots of the real app.
# Accepted evidence: a Windows capture under build/studio-x64/capturas/ (.png) or the GitHub
# Actions run that holds the iPad simulator screenshots.
MATRIX_REL = "docs/matriz/matriz_987.csv"
CAPTURE_RE = re.compile(
    r"(build/studio-x64/capturas/[^;\s,|]+\.png|https://github\.com/[^\s;,|]+/actions/runs/\d+)",
    re.IGNORECASE,
)


def visual_evidence_violations(text: str, check_files: bool) -> list[str]:
    import csv
    import io

    missing: list[str] = []
    broken: list[str] = []
    for row in csv.DictReader(io.StringIO(text, newline="")):
        estado = (row.get("estado_implementacion") or "").strip()
        verif = (row.get("verificacion_independiente") or "").strip()
        if estado != "Implementado completamente" and verif != "Verificado por otro agente":
            continue
        rid = row.get("id") or "?"
        refs = CAPTURE_RE.findall((row.get("evidencia_pruebas") or "").replace("\\", "/"))
        if not refs:
            missing.append(rid)
            continue
        if check_files:
            for ref in refs:
                if ref.lower().startswith("build/") and not (ROOT / ref).is_file():
                    broken.append(f"{rid}: {ref}")
    errors: list[str] = []
    if missing:
        more = " ..." if len(missing) > 12 else ""
        errors.append(
            f"[SIN_EVIDENCIA_VISUAL] {len(missing)} fila(s) de {MATRIX_REL} dicen implementado o "
            f"verificado sin capturas en 'evidencia_pruebas' (AGENTS.md, regla 10): "
            f"{', '.join(missing[:12])}{more}"
        )
    for b in broken[:12]:
        errors.append(f"[CAPTURA_INEXISTENTE] {b} no existe (AGENTS.md, regla 10)")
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


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--staged", action="store_true", help="Check staged Git paths + root rules")
    args = ap.parse_args()

    errors: list[str] = []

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

    # 3c. Visual evidence gate on the 987-row matrix (AGENTS.md, rule 10). With --staged it checks
    # the staged matrix only when the commit touches it; otherwise the file on disk.
    matrix_text = None
    if args.staged:
        rc, staged_names = run_git(["diff", "--cached", "--name-only"])
        if rc == 0 and MATRIX_REL in staged_names.splitlines():
            blob = subprocess.run(["git", "-C", str(ROOT), "cat-file", "blob", f":{MATRIX_REL}"],
                                  capture_output=True)
            if blob.returncode == 0:
                matrix_text = blob.stdout.decode("utf-8-sig", errors="replace")
    elif (ROOT / MATRIX_REL).is_file():
        matrix_text = (ROOT / MATRIX_REL).read_text(encoding="utf-8-sig", errors="replace")
    if matrix_text is not None:
        in_ci = bool(os.environ.get("GITHUB_ACTIONS") or os.environ.get("CI"))
        errors.extend(visual_evidence_violations(matrix_text, check_files=not in_ci))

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
