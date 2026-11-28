#!/usr/bin/env python3
"""Tabla función por función (plan del 28-nov-2026, paso 1).

Cada fila de la matriz (docs/matriz/matriz_987.csv) queda ligada en docs/matriz/vinculos.csv a:
  - los comandos del registro que la cumplen (studio/app_core/command_catalog_table.hpp),
  - su lugar en la ventana combinada (paleta, barra contextual, menú, Ajustes, Biblioteca),
  - su estado real (ver abajo),
  - qué le falta, en una frase.

Estados reales:
  - real: aprobada en la matriz, con su ficha docs/verificaciones/<ID>.md y la revisión de otro
    agente o del dueño (reglas 10 a 12). Nadie la marca así por leer código.
  - conectado: el código hace el trabajo de verdad y la persona llega a él desde la ventana actual
    (barra, menú, Ctrl+K o atajo). Sin capturas ni revisión todavía: NO es «implementado».
  - simulado: dice hacer algo que no hace (regla 14).
  - motor_sin_conectar: el código existe, pero la ventana no lo usa (solo pruebas o MCP).
  - falta: no existe todavía.
  - no_aplica: fuera del alcance, con su razón (la matriz también la marca «No aplica»).

Las filas con revision=revisada las llenó una persona o un agente leyendo el código y nunca se
sobrescriben. Para las demás (revision=propuesta) el script deja candidatos calculados por
parecido de palabras: son pistas para revisar, NO cuentan como vínculo.

Uso:
  python tools/vinculos_matriz.py proponer   # crea o completa la tabla con candidatos
  python tools/vinculos_matriz.py validar    # comprueba la tabla contra la matriz y el catálogo
  python tools/vinculos_matriz.py resumen    # cuenta filas por estado y por área
"""

from __future__ import annotations

import argparse
import collections
import csv
import io
import math
import pathlib
import re
import sys
import unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
MATRIX = ROOT / "docs" / "matriz" / "matriz_987.csv"
TABLE = ROOT / "docs" / "matriz" / "vinculos.csv"
CATALOG = ROOT / "studio" / "app_core" / "command_catalog_table.hpp"
REGISTRY = ROOT / "studio" / "app_core" / "command_registry.cpp"
EXPERIMENTAL = ROOT / "studio" / "app" / "studio_funciones_experimentales.hpp"

COLUMNS = ["id", "dominio", "aplicacion", "caracteristica", "estado_matriz", "revision", "comandos",
           "lugar", "estado_real", "que_falta", "candidatos", "lugar_propuesto", "nota_27nov"]
REAL_STATES = ("real", "conectado", "simulado", "motor_sin_conectar", "falta", "no_aplica")
UI_REGISTRY = ROOT / "studio" / "app_core" / "ui_registry.cpp"
APP_DIR = ROOT / "studio" / "app"
FICHAS = ROOT / "docs" / "verificaciones"
# Lugares de la ventana combinada (maqueta «Dónde vive cada función»): paleta, lo que aparece según
# lo que haces, menús, Biblioteca y Ajustes, más la barra superior, la barra lateral y los paneles.
# Ctrl+K llega a todo, pero no cuenta como lugar. «ipad.» es lo que solo existe en el iPad.
PLACE_PREFIXES = ("paleta", "contextual.", "menu.archivo", "menu.edicion", "menu.insertar", "menu.pagina",
                  "menu.ver", "menu.estudio", "menu.ayuda", "barra.superior", "barra.lateral", "barra.grabar",
                  "panel.", "biblioteca", "ajustes", "ipad.")

# Where each area lives in the combined window by default (only a proposal for the reviewer).
DEFAULT_PLACE = {
    "INK": "paleta", "EDIT": "contextual.seleccion", "ORG": "biblioteca", "PDF": "contextual.pdf",
    "EXT": "menu.archivo", "UI": "ajustes", "SYNC": "ajustes.sincronizacion", "AUD": "barra.grabar",
    "AI": "ctrlk", "DATA": "menu.insertar", "COL": "compartir", "MATH": "contextual.formula",
    "LINK": "menu.insertar",
}
# Command categories that usually serve each area (a small bonus when ranking candidates).
AREA_CATEGORIES = {
    "INK": {"tinta", "herramientas", "general", "papel"},
    "EDIT": {"objetos", "edicion", "bloques", "elementos", "multimedia", "capas"},
    "ORG": {"organizacion", "conocimiento", "biblioteca", "cuaderno", "paginas", "papel", "capas"},
    "PDF": {"estudio pdf", "archivo", "seguridad"},
    "EXT": {"interoperabilidad", "importar y exportar", "archivo"},
    "UI": {"vista", "ajustes", "accesibilidad", "interfaz", "rendimiento", "menus", "presentacion"},
    "SYNC": {"sincronizacion", "colaboracion", "seguridad"},
    "AUD": {"audio", "multimedia", "automatizaciones"},
    "AI": {"ia", "asistente", "estudio", "automatizaciones"},
    "DATA": {"bases de datos", "bloques"},
    "COL": {"colaboracion", "presentacion"},
    "MATH": {"stem", "matematicas", "estudio"},
    "LINK": {"conocimiento", "multimedia", "bloques"},
}
STOP = set("""de la el los las y o u en con por para un una unos unas del al a se que su sus es
como mas sin entre desde hasta sobre tras cada todo toda todos todas otro otra lo le les ya no si
the of and or to in on with for an a by from as at is are be into via per your you""".split())


def strip_accents(s: str) -> str:
    return "".join(c for c in unicodedata.normalize("NFKD", s) if not unicodedata.combining(c))


def features(text: str) -> set[str]:
    words = re.findall(r"[a-z0-9]+", strip_accents(text.lower()))
    out = set()
    for w in words:
        if w in STOP or len(w) < 3:
            continue
        out.add(w[:6])  # crude stem: Spanish words share their first letters (resaltar/resaltador)
    return out


def decode_c_literal(body: str) -> str:
    raw = bytearray()
    i = 0
    while i < len(body):
        c = body[i]
        if c == "\\" and i + 1 < len(body):
            n = body[i + 1]
            if n == "x":
                j = i + 2
                while j < len(body) and j < i + 4 and body[j] in "0123456789abcdefABCDEF":
                    j += 1
                raw.append(int(body[i + 2:j], 16))
                i = j
                continue
            raw += {"n": b"\n", "t": b"\t", '"': b'"', "\\": b"\\", "'": b"'"}.get(n, n.encode("utf-8"))
            i += 2
            continue
        raw += c.encode("utf-8")
        i += 1
    return raw.decode("utf-8", errors="replace")


def c_strings(line: str) -> list[str]:
    """String literals of a C++ line, with adjacent literals ("a" "b") joined as C does."""
    out: list[str] = []
    i = 0
    joining = False
    while i < len(line):
        if line[i] == '"':
            j = i + 1
            while j < len(line) and line[j] != '"':
                j += 2 if line[j] == "\\" else 1
            value = decode_c_literal(line[i + 1:j])
            if joining and out:
                out[-1] += value
            else:
                out.append(value)
            i = j + 1
            k = i
            while k < len(line) and line[k] in " \t":
                k += 1
            joining = k < len(line) and line[k] == '"'
            i = k if joining else i
            continue
        i += 1
    return out


def load_catalog() -> dict[str, dict]:
    text = CATALOG.read_text(encoding="utf-8", errors="replace")
    body = text[text.index("kStaticCommandSpecs[] = {"):]
    cmds: dict[str, dict] = {}
    for line in body.splitlines():
        s = line.strip()
        if not s.startswith("{"):
            continue
        legacy = s[1:].split(",", 1)[0].strip()
        vals = c_strings(s)
        if len(vals) < 9:
            continue
        cid = vals[0]
        cmds[cid] = {
            "id": cid, "legacy": legacy.split("::")[-1], "nombre": vals[2], "descripcion": vals[4],
            "categoria": vals[6], "palabras": vals[8], "experimental": False,
        }
    # Experimental commands: the canonical list in the registry plus the legacy list.
    reg = REGISTRY.read_text(encoding="utf-8", errors="replace") if REGISTRY.is_file() else ""
    m = re.search(r"isExperimentalCanonical\s*=\s*(.*?);", reg, re.S)
    canonical = set(re.findall(r'd\.id == "([^"]+)"', m.group(1))) if m else set()
    exp = EXPERIMENTAL.read_text(encoding="utf-8", errors="replace") if EXPERIMENTAL.is_file() else ""
    legacy_exp = set(re.findall(r"CmdIds::(CMD_[A-Z0-9_]+)", exp))
    for c in cmds.values():
        c["experimental"] = c["id"] in canonical or c["legacy"] in legacy_exp
        c["feat"] = features(" ".join([c["nombre"], c["descripcion"], c["palabras"],
                                       c["id"].replace(".", " ").replace("_", " ")]))
    return cmds


def reachable_from_window(cmds: dict[str, dict]) -> set[str]:
    """Comandos a los que la persona llega desde la ventana actual de Windows.

    - Todo comando con id legado y no experimental: sale en Ctrl+K y ExecuteToolbarCommand lo
      ejecuta (con su caso propio o, desde el 28-nov, por la red de seguridad del registro).
    - Los comandos nuevos (sin id legado) solo si el árbol de interfaz (ui_registry.cpp) los pone en
      un menú o la ventana los llama por su nombre (Ejecutar("...")). Los demás solo existen por MCP.
    """
    out = {c["id"] for c in cmds.values() if c["legacy"] not in ("0", "") and not c["experimental"]}
    ui = UI_REGISTRY.read_text(encoding="utf-8", errors="replace") if UI_REGISTRY.is_file() else ""
    named = set(re.findall(r'"([a-z0-9_]+\.[a-z0-9_.]+)"', ui))
    for p in APP_DIR.glob("*.cpp"):
        named |= set(re.findall(r'Ejecutar\(\s*"([a-z0-9_.]+)"', p.read_text(encoding="utf-8", errors="replace")))
    out |= {cid for cid in named if cid in cmds and not cmds[cid]["experimental"]}
    return out


def is_approved(matrix_row: dict) -> bool:
    return ((matrix_row.get("estado_implementacion") or "").strip() == "Implementado completamente"
            or (matrix_row.get("verificacion_independiente") or "").strip() == "Verificado por otro agente")


def load_matrix() -> list[dict]:
    return list(csv.DictReader(open(MATRIX, encoding="utf-8", newline="")))


def load_table() -> dict[str, dict]:
    if not TABLE.is_file():
        return {}
    return {r["id"]: r for r in csv.DictReader(open(TABLE, encoding="utf-8", newline=""))}


def write_table(rows: list[dict]) -> None:
    out = io.StringIO(newline="")
    w = csv.DictWriter(out, fieldnames=COLUMNS, lineterminator="\n")
    w.writeheader()
    for r in rows:
        w.writerow({k: r.get(k, "") for k in COLUMNS})
    TABLE.write_text(out.getvalue(), encoding="utf-8", newline="")


def note_27nov(notas: str) -> str:
    m = re.search(r"\[Revisi[oó]n de c[oó]digo 2026-11-27\]\s*(.*?)(?=\s*\[|$)", notas or "", re.S)
    return (m.group(1).strip() if m else "")[:300]


def rank(row: dict, cmds: dict[str, dict], idf: dict[str, float]) -> list[tuple[str, float]]:
    want = features(row["caracteristica"])
    area = AREA_CATEGORIES.get(row["dominio"], set())
    scored = []
    for c in cmds.values():
        common = want & c["feat"]
        if not common:
            continue
        score = sum(idf.get(f, 0.0) for f in common) / math.sqrt(len(want) + 1)
        if strip_accents(c["categoria"].lower()) in area:
            score *= 1.35
        scored.append((c["id"], round(score, 2)))
    scored.sort(key=lambda t: -t[1])
    return scored[:3]


def cmd_proponer(_args) -> int:
    cmds = load_catalog()
    df = collections.Counter(f for c in cmds.values() for f in c["feat"])
    idf = {f: math.log(len(cmds) / n) for f, n in df.items()}
    old = load_table()
    rows = []
    kept = 0
    for m in load_matrix():
        prev = old.get(m["id"])
        if prev and prev.get("revision") == "revisada":
            rows.append(prev)
            kept += 1
            continue
        cands = rank(m, cmds, idf)
        rows.append({
            "id": m["id"], "dominio": m["dominio"], "aplicacion": m["aplicacion"],
            "caracteristica": m["caracteristica"], "estado_matriz": m["estado_implementacion"],
            "revision": "propuesta", "comandos": "", "lugar": "", "estado_real": "", "que_falta": "",
            "candidatos": " ".join(f"{cid}:{s}" for cid, s in cands),
            "lugar_propuesto": DEFAULT_PLACE.get(m["dominio"], ""),
            "nota_27nov": note_27nov(m.get("notas", "")),
        })
    write_table(rows)
    print(f"Escrito {TABLE.relative_to(ROOT)}: {len(rows)} filas ({kept} revisadas conservadas, "
          f"{len(rows) - kept} propuestas). Catálogo: {len(cmds)} comandos, "
          f"{sum(1 for c in cmds.values() if c['experimental'])} experimentales.")
    return 0


def cmd_validar(_args) -> int:
    cmds = load_catalog()
    reachable = reachable_from_window(cmds)
    matrix = {m["id"]: m for m in load_matrix()}
    table = load_table()
    errors: list[str] = []
    missing = sorted(set(matrix) - set(table))
    extra = sorted(set(table) - set(matrix))
    if missing:
        errors.append(f"faltan {len(missing)} filas de la matriz en la tabla: {', '.join(missing[:8])}")
    if extra:
        errors.append(f"sobran {len(extra)} filas que no están en la matriz: {', '.join(extra[:8])}")
    for rid, r in table.items():
        rev = r.get("revision", "")
        if rev not in ("propuesta", "revisada"):
            errors.append(f"{rid}: revision «{rev}» no es propuesta ni revisada")
            continue
        if rev == "propuesta":
            if r.get("comandos") or r.get("estado_real"):
                errors.append(f"{rid}: una propuesta no puede tener comandos ni estado real; revísala primero")
            continue
        est = r.get("estado_real", "")
        if est not in REAL_STATES:
            errors.append(f"{rid}: estado_real «{est}» no válido ({', '.join(REAL_STATES)})")
        ids = [c for c in r.get("comandos", "").split() if c]
        unknown = [c for c in ids if c not in cmds]
        if unknown:
            errors.append(f"{rid}: comandos que no existen en el catálogo: {', '.join(unknown)}")
        if est in ("real", "conectado"):
            if not ids:
                errors.append(f"{rid}: «{est}» sin comando")
            if any(cmds.get(c, {}).get("experimental") for c in ids):
                errors.append(f"{rid}: «{est}» con un comando experimental")
            if ids and not any(c in reachable for c in ids):
                errors.append(f"{rid}: «{est}» pero ningún comando se alcanza desde la ventana "
                              f"(solo por MCP): es «motor_sin_conectar»")
        if est == "real":
            if not is_approved(matrix.get(rid, {})):
                errors.append(f"{rid}: «real» exige la fila aprobada en la matriz (reglas 10 y 11)")
            if not (FICHAS / f"{rid}.md").is_file():
                errors.append(f"{rid}: «real» exige su ficha {FICHAS.relative_to(ROOT).as_posix()}/{rid}.md (regla 12)")
        if est in ("simulado", "motor_sin_conectar") and is_approved(matrix.get(rid, {})):
            errors.append(f"{rid}: «{est}» no puede estar aprobada en la matriz")
        if est not in ("falta", "no_aplica") and not r.get("lugar"):
            errors.append(f"{rid}: sin lugar en la ventana combinada")
        lugar = r.get("lugar", "")
        if lugar and not lugar.startswith(PLACE_PREFIXES):
            errors.append(f"{rid}: lugar «{lugar}» fuera del vocabulario ({', '.join(PLACE_PREFIXES)})")
        if est != "real" and not r.get("que_falta"):
            errors.append(f"{rid}: falta decir qué le falta")
        if est == "no_aplica" and matrix.get(rid, {}).get("estado_implementacion") != "No aplica":
            errors.append(f"{rid}: «no_aplica» en la tabla pero la matriz no la marca así")
    if errors:
        print(f"TABLA CON {len(errors)} PROBLEMA(S):")
        for e in errors[:80]:
            print("  -", e)
        if len(errors) > 80:
            print(f"  ... +{len(errors) - 80} más")
        return 1
    print(f"TABLA CORRECTA: {len(table)} filas.")
    return 0


def cmd_resumen(_args) -> int:
    table = load_table()
    if not table:
        print("No hay tabla todavía: corre «proponer».")
        return 1
    by_rev = collections.Counter(r["revision"] for r in table.values())
    by_state = collections.Counter(r["estado_real"] or "sin revisar" for r in table.values())
    print(f"{len(table)} filas · revisadas {by_rev.get('revisada', 0)} · propuestas {by_rev.get('propuesta', 0)}")
    for state, n in by_state.most_common():
        print(f"  {state}: {n}")
    per_area = collections.defaultdict(collections.Counter)
    for r in table.values():
        per_area[r["dominio"]][r["revision"]] += 1
    for area, c in sorted(per_area.items(), key=lambda t: -sum(t[1].values())):
        print(f"  {area}: {c.get('revisada', 0)} revisadas de {sum(c.values())}")
    return 0


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("proponer")
    sub.add_parser("validar")
    sub.add_parser("resumen")
    args = ap.parse_args()
    return {"proponer": cmd_proponer, "validar": cmd_validar, "resumen": cmd_resumen}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
