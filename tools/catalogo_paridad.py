#!/usr/bin/env python3
"""Generador y validador del catálogo consolidado de paridad de CuadernU frente a
Microsoft OneNote, GoodNotes 6 y Notability (docs/paridad/).

Fuentes de solo lectura:
  - docs/matriz/matriz_987.csv
  - docs/matriz/vinculos.csv

Entradas mantenidas en docs/paridad/:
  - docs/paridad/capacidades.csv       (partición exacta 1-a-1 de los 987 IDs + capacidades nuevas)
  - docs/paridad/adiciones_matriz.csv  (filas nuevas fuera de las 987, incluido el dominio SET, en Pendiente)

Salida generada de forma determinista:
  - docs/paridad/CATALOGO_PARIDAD.md

Uso:
  python tools/catalogo_paridad.py generar
  python tools/catalogo_paridad.py validar
  python tools/catalogo_paridad.py resumen
"""

from __future__ import annotations

import argparse
import collections
import csv
import pathlib
import re
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
MATRIX_CSV = ROOT / "docs" / "matriz" / "matriz_987.csv"
VINCULOS_CSV = ROOT / "docs" / "matriz" / "vinculos.csv"
DEFAULT_CAP_CSV = ROOT / "docs" / "paridad" / "capacidades.csv"
DEFAULT_ADD_CSV = ROOT / "docs" / "paridad" / "adiciones_matriz.csv"
DEFAULT_DOC_MD = ROOT / "docs" / "paridad" / "CATALOGO_PARIDAD.md"

CAP_COLUMNS = ["capacidad_id", "dominio", "nombre", "on", "gn", "nt", "ids_matriz", "nueva"]
VALID_DOMAINS = {
    "ORG", "INK", "EDIT", "PDF", "MATH", "AUD", "LINK",
    "AI", "COL", "SYNC", "EXT", "UI", "DATA", "SET",
}
VALID_PRIORITIES = {"P0", "P1", "P2"}
CAP_ID_RE = re.compile(r"^(S(?:0[1-9]|1[0-9]))-(\d{2})$")
ADD_ID_RE = re.compile(r"^([A-Z]{2})-([A-Z]+)-(\d{3,4})$")
CAP_TAG_RE = re.compile(r"\[Catálogo paridad [0-9-]+ \| (S\d{2}-\d{2})\]")

SECTION_TITLES = {
    "S01": "1. Herramientas de escritura",
    "S02": "2. Borrar, seleccionar y transformar",
    "S03": "3. Formas, reglas y geometría",
    "S04": "4. Gestos, lápiz y tacto",
    "S05": "5. Reconocimiento y tinta inteligente",
    "S06": "6. Páginas, papel y lienzo",
    "S07": "7. Objetos y contenido en la página",
    "S08": "8. Organización y biblioteca",
    "S09": "9. Búsqueda",
    "S10": "10. PDF y documentos",
    "S11": "11. Matemáticas",
    "S12": "12. Audio, video y voz",
    "S13": "13. Estudio e IA",
    "S14": "14. Sincronización, respaldo y seguridad",
    "S15": "15. Compartir, colaborar y enseñar",
    "S16": "16. Importar y exportar",
    "S17": "17. Interfaz y plataforma",
    "S18": "18. Opciones y personalizaciones (dominio `SET`)",
    "S19": "19. Más allá de OneNote, GoodNotes 6 y Notability (resto de las 987 filas)",
}

STATE_LABELS = {
    "real": "Real (verificado)",
    "conectado": "Conectado",
    "motor_sin_conectar": "Motor sin conectar",
    "simulado": "Simulado",
    "falta": "Falta",
    "no_aplica": "No aplica",
}


def load_csv(path: pathlib.Path) -> tuple[list[str], list[dict[str, str]]]:
    with open(path, encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        return list(reader.fieldnames or []), list(reader)


def clean_note_snippet(raw: str, max_len: int = 105) -> str:
    text = (raw or "").strip()
    if not text:
        return ""
    text = re.sub(r"\[Regla 10[^\]]*\].*$", "", text).strip()
    text = re.sub(r"\[Bloque N0[^\]]*\]", "", text).strip()
    if text.startswith("No se revisó esta función en particular."):
        return ""
    first = re.split(r"(?<=[.;])\s+", text, maxsplit=1)[0].strip().rstrip(";").strip()
    first = first.replace("|", "/")
    if len(first) > max_len:
        first = first[: max_len - 1].rstrip() + "…"
    return first


def summarize_capability_status(
    cap: dict[str, str],
    matrix_by_id: dict[str, dict[str, str]],
    vinculos_by_id: dict[str, dict[str, str]],
    add_by_cap: dict[str, list[dict[str, str]]],
) -> tuple[str, str]:
    """Devuelve (celda_estado, celda_matriz) calculadas exclusivamente desde los cuatro CSV."""
    cap_id = cap["capacidad_id"]
    if cap["nueva"] == "1":
        adds = add_by_cap.get(cap_id, [])
        add_ids = ", ".join(a["id"] for a in adds) if adds else "sin ID"
        estados = sorted({a["estado_implementacion"] for a in adds})
        est_txt = "/".join(estados) if estados else "Pendiente"
        return f"Falta (nueva, {est_txt})", f"**NUEVA** (`{add_ids}`)"

    ids = [x for x in cap["ids_matriz"].split() if x]
    if len(ids) <= 3:
        matriz_cell = ", ".join(f"`{i}`" for i in ids)
    else:
        matriz_cell = f"`{ids[0]}`, `{ids[1]}` (+{len(ids) - 2} más; {len(ids)} filas)"

    vrows = [vinculos_by_id[i] for i in ids]
    mrows = [matrix_by_id[i] for i in ids]

    active_pairs = [
        (m, v) for m, v in zip(mrows, vrows)
        if m.get("estado_implementacion") != "No aplica" and v.get("estado_real") != "no_aplica"
    ]
    if not active_pairs:
        return f"No aplica ({len(ids)} filas)", matriz_cell

    reviewed = [(m, v) for m, v in active_pairs if v.get("revision") == "revisada"]
    unreviewed = [(m, v) for m, v in active_pairs if v.get("revision") != "revisada"]

    parts: list[str] = []
    detail = ""

    if reviewed:
        rc = collections.Counter(v.get("estado_real", "") for _, v in reviewed)
        if len(reviewed) == len(active_pairs) and len(rc) == 1:
            only_state = next(iter(rc))
            parts.append(f"{STATE_LABELS.get(only_state, only_state)} ({len(reviewed)}/{len(active_pairs)})")
        else:
            order = ("real", "conectado", "motor_sin_conectar", "simulado", "falta")
            segs = [f"{STATE_LABELS[s]}: {rc[s]}" for s in order if rc[s]]
            parts.append(" · ".join(segs))
        for _, v in reviewed:
            cand = clean_note_snippet(v.get("que_falta", ""))
            if cand:
                detail = cand
                break

    if unreviewed:
        mc = collections.Counter(m.get("estado_implementacion", "") for m, _ in unreviewed)
        rejected = sum(
            1 for m, _ in unreviewed
            if (m.get("verificacion_independiente") or "").strip() == "Rechazado por otro agente"
        )
        sub: list[str] = []
        if mc["A medias"]:
            sub.append(f"{mc['A medias']} a medias")
        if mc["Pendiente"]:
            sub.append(f"{mc['Pendiente']} pendiente" + ("s" if mc["Pendiente"] != 1 else ""))
        if rejected:
            sub.append(f"{rejected} rechazada" + ("s" if rejected != 1 else "") + " 27-nov")
        parts.append(f"Sin revisar ({', '.join(sub)})")
        if not detail:
            for _, v in unreviewed:
                cand = clean_note_snippet(v.get("nota_27nov", ""))
                if cand:
                    detail = cand
                    break

    status_cell = "; ".join(parts)
    if detail:
        status_cell += f" — {detail}"
    return status_cell, matriz_cell


def validate_all(
    cap_path: pathlib.Path,
    add_path: pathlib.Path,
    doc_path: pathlib.Path | None = None,
) -> tuple[list[str], dict[str, int]]:
    errors: list[str] = []
    stats: dict[str, int] = {}

    if not MATRIX_CSV.is_file():
        return [f"No existe {MATRIX_CSV}"], stats
    if not VINCULOS_CSV.is_file():
        return [f"No existe {VINCULOS_CSV}"], stats
    if not cap_path.is_file():
        return [f"No existe {cap_path}"], stats
    if not add_path.is_file():
        return [f"No existe {add_path}"], stats

    m_cols, m_rows = load_csv(MATRIX_CSV)
    v_cols, v_rows = load_csv(VINCULOS_CSV)
    c_cols, c_rows = load_csv(cap_path)
    a_cols, a_rows = load_csv(add_path)

    if c_cols != CAP_COLUMNS:
        errors.append(f"Columnas de capacidades.csv no válidas: {c_cols} != {CAP_COLUMNS}")
    if a_cols != m_cols:
        errors.append("adiciones_matriz.csv no tiene exactamente las mismas columnas que matriz_987.csv")

    matrix_by_id = {r["id"]: r for r in m_rows if r.get("id")}
    vinculos_by_id = {r["id"]: r for r in v_rows if r.get("id")}
    if set(matrix_by_id) != set(vinculos_by_id):
        errors.append("matriz_987.csv y vinculos.csv no contienen exactamente los mismos IDs")

    # Existing numeric suffixes per app in matriz_987.csv
    matrix_app_nums: dict[str, set[int]] = collections.defaultdict(set)
    for mid in matrix_by_id:
        m = ADD_ID_RE.match(mid)
        if m:
            matrix_app_nums[m.group(1)].add(int(m.group(3)))

    # Validate capacidades.csv
    seen_cap_ids: set[str] = set()
    assigned_matrix_ids: dict[str, str] = {}
    new_cap_ids: set[str] = set()

    for idx, cap in enumerate(c_rows, start=2):
        cid = (cap.get("capacidad_id") or "").strip()
        dom = (cap.get("dominio") or "").strip()
        nombre = (cap.get("nombre") or "").strip()
        on = (cap.get("on") or "").strip()
        gn = (cap.get("gn") or "").strip()
        nt = (cap.get("nt") or "").strip()
        nueva = (cap.get("nueva") or "").strip()
        ids = [x for x in (cap.get("ids_matriz") or "").split() if x]

        m_cid = CAP_ID_RE.match(cid)
        if not m_cid:
            errors.append(f"capacidades.csv:{idx}: capacidad_id '{cid}' no cumple S01-01..S19-99")
            sec = ""
        else:
            sec = m_cid.group(1)

        if cid in seen_cap_ids:
            errors.append(f"capacidades.csv:{idx}: capacidad_id repetido '{cid}'")
        seen_cap_ids.add(cid)

        if dom not in VALID_DOMAINS:
            errors.append(f"{cid}: dominio '{dom}' fuera de {sorted(VALID_DOMAINS)}")
        if not nombre:
            errors.append(f"{cid}: nombre vacío")
        if any(flag not in ("0", "1") for flag in (on, gn, nt, nueva)):
            errors.append(f"{cid}: on/gn/nt/nueva deben ser '0' o '1'")

        if nueva == "1":
            new_cap_ids.add(cid)
            if ids:
                errors.append(f"{cid}: nueva=1 no puede declarar ids_matriz ({ids})")
        elif nueva == "0":
            if not ids:
                errors.append(f"{cid}: nueva=0 exige al menos un ID en ids_matriz")

        # App citation rule: every capability must cite at least one app
        has_core_rival = (on == "1" or gn == "1" or nt == "1")
        if sec != "S19" and not has_core_rival:
            errors.append(f"{cid}: capacidad en {sec} no cita ninguna app (on/gn/nt todos en 0)")
        if sec == "S19" and not ids and not has_core_rival:
            errors.append(f"{cid}: capacidad en S19 no cita ninguna app ni IDs de matriz")

        for rid in ids:
            if rid not in matrix_by_id:
                errors.append(f"{cid}: ID '{rid}' no existe en matriz_987.csv")
                continue
            if rid in assigned_matrix_ids:
                errors.append(f"ID '{rid}' duplicado en capacidades '{assigned_matrix_ids[rid]}' y '{cid}'")
            else:
                assigned_matrix_ids[rid] = cid

            mrow = matrix_by_id[rid]
            if mrow.get("estado_implementacion") != "No aplica":
                app_pref = rid.split("-")[0]
                if sec != "S19":
                    if app_pref == "ON" and on != "1":
                        errors.append(f"{cid}: incluye {rid} pero on=0")
                    if app_pref == "GN" and gn != "1":
                        errors.append(f"{cid}: incluye {rid} pero gn=0")
                    if app_pref == "NT" and nt != "1":
                        errors.append(f"{cid}: incluye {rid} pero nt=0")
                else:
                    if app_pref in ("ON", "GN", "NT"):
                        errors.append(f"{cid}: fila activa {rid} de ON/GN/NT no debe quedar en S19")

    unassigned = sorted(set(matrix_by_id) - set(assigned_matrix_ids))
    if unassigned:
        errors.append(
            f"{len(unassigned)} ID(s) de matriz_987.csv quedaron sin capacidad: {', '.join(unassigned[:10])}"
        )

    # Validate adiciones_matriz.csv
    seen_add_ids: set[str] = set()
    seen_add_app_nums: dict[str, set[int]] = collections.defaultdict(set)
    linked_caps: set[str] = set()

    for idx, row in enumerate(a_rows, start=2):
        aid = (row.get("id") or "").strip()
        dom = (row.get("dominio") or "").strip()
        car = (row.get("caracteristica") or "").strip()
        prio = (row.get("prioridad") or "").strip()
        fase = (row.get("fase") or "").strip()
        estado = (row.get("estado_implementacion") or "").strip()
        verif = (row.get("verificacion_independiente") or "").strip()
        resp = (row.get("responsable_implementacion") or "").strip()
        rev = (row.get("revisor_independiente") or "").strip()
        fver = (row.get("fecha_verificacion") or "").strip()
        crit = (row.get("criterio_medible") or "").strip()
        notas = (row.get("notas") or "").strip()

        m_aid = ADD_ID_RE.match(aid)
        if not m_aid:
            errors.append(f"adiciones_matriz.csv:{idx}: ID '{aid}' no cumple formato APP-DOM-NNN")
        else:
            app_p, dom_p, num_s = m_aid.group(1), m_aid.group(2), int(m_aid.group(3))
            if dom_p != dom:
                errors.append(f"{aid}: dominio del ID '{dom_p}' != columna dominio '{dom}'")
            if num_s in matrix_app_nums.get(app_p, set()):
                errors.append(f"{aid}: índice numérico {num_s} choca con una fila existente de {app_p} en matriz_987.csv")
            if num_s in seen_add_app_nums[app_p]:
                errors.append(f"{aid}: índice numérico {num_s} repetido para {app_p} en adiciones_matriz.csv")
            seen_add_app_nums[app_p].add(num_s)

        if aid in matrix_by_id:
            errors.append(f"{aid}: repite un ID ya existente en matriz_987.csv")
        if aid in seen_add_ids:
            errors.append(f"{aid}: ID repetido dentro de adiciones_matriz.csv")
        seen_add_ids.add(aid)

        if dom not in VALID_DOMAINS:
            errors.append(f"{aid}: dominio '{dom}' no válido")
        if not car:
            errors.append(f"{aid}: caracteristica vacía")
        if prio not in VALID_PRIORITIES:
            errors.append(f"{aid}: prioridad '{prio}' fuera de P0/P1/P2")
        if not fase or not crit:
            errors.append(f"{aid}: 'fase' y 'criterio_medible' son obligatorios")
        if estado != "Pendiente":
            errors.append(f"{aid}: estado_implementacion debe ser 'Pendiente' (actual: '{estado}')")
        if verif != "No verificado":
            errors.append(f"{aid}: verificacion_independiente debe ser 'No verificado' (actual: '{verif}')")
        if resp or rev or fver:
            errors.append(f"{aid}: fila nueva Pendiente no debe tener responsable, revisor ni fecha (reglas 11 y 19)")

        m_tag = CAP_TAG_RE.search(notas)
        if not m_tag:
            errors.append(f"{aid}: columna 'notas' debe enlazar su capacidad [Catálogo paridad YYYY-MM-DD | SXX-YY]")
        else:
            ref_cap = m_tag.group(1)
            if ref_cap not in new_cap_ids:
                errors.append(f"{aid}: enlaza '{ref_cap}', que no es una capacidad con nueva=1")
            linked_caps.add(ref_cap)

    unlinked_new_caps = sorted(new_cap_ids - linked_caps)
    if unlinked_new_caps:
        errors.append(
            f"Capacidades con nueva=1 sin fila en adiciones_matriz.csv: {', '.join(unlinked_new_caps[:10])}"
        )

    if doc_path is not None and doc_path.is_file() and not errors:
        expected_md = render_markdown(m_rows, v_rows, c_rows, a_rows)
        actual_md = doc_path.read_text(encoding="utf-8")
        if actual_md != expected_md:
            rel_doc = doc_path.relative_to(ROOT) if doc_path.is_relative_to(ROOT) else doc_path
            errors.append(
                f"{rel_doc} está desactualizado respecto a los CSV; ejecuta 'generar'"
            )

    stats = {
        "matrix_total": len(m_rows),
        "matrix_assigned": len(assigned_matrix_ids),
        "capabilities_total": len(c_rows),
        "capabilities_new": len(new_cap_ids),
        "additions_total": len(a_rows),
    }
    return errors, stats


def render_markdown(
    m_rows: list[dict[str, str]],
    v_rows: list[dict[str, str]],
    c_rows: list[dict[str, str]],
    a_rows: list[dict[str, str]],
) -> str:
    matrix_by_id = {r["id"]: r for r in m_rows}
    vinculos_by_id = {r["id"]: r for r in v_rows}
    add_by_cap: dict[str, list[dict[str, str]]] = collections.defaultdict(list)
    for a in a_rows:
        m = CAP_TAG_RE.search(a.get("notas") or "")
        if m:
            add_by_cap[m.group(1)].append(a)

    # Global exact counters
    m_states = collections.Counter(r["estado_implementacion"] for r in m_rows)
    v_rev = collections.Counter(r["revision"] for r in v_rows)
    v_real = collections.Counter(
        r["estado_real"] for r in v_rows if r["revision"] == "revisada"
    )

    s01_17 = [c for c in c_rows if c["capacidad_id"][:3] not in ("S18", "S19")]
    s18 = [c for c in c_rows if c["capacidad_id"].startswith("S18")]
    s19 = [c for c in c_rows if c["capacidad_id"].startswith("S19")]

    breadth = collections.Counter(
        int(c["on"]) + int(c["gn"]) + int(c["nt"]) for c in s01_17
    )
    func_new = sum(1 for c in s01_17 if c["nueva"] == "1")
    func_existing = len(s01_17) - func_new

    lines: list[str] = [
        "# Catálogo completo de paridad de CuadernU frente a OneNote, GoodNotes 6 y Notability",
        "",
        "> **Archivo generado automáticamente** por `tools/catalogo_paridad.py generar` a partir de "
        "`docs/matriz/matriz_987.csv`, `docs/matriz/vinculos.csv`, `docs/paridad/capacidades.csv` y "
        "`docs/paridad/adiciones_matriz.csv`. No editar a mano.",
        "",
        "## Resumen cuantitativo exacto",
        "",
        "| Métrica | Valor exacto | Fuente |",
        "|---|---:|---|",
        f"| Filas totales en `matriz_987.csv` | **{len(m_rows)}** (`{m_states['Implementado completamente']}` implementadas con capturas, `{m_states['A medias']}` a medias, `{m_states['Pendiente']}` pendientes, `{m_states['No aplica']}` no aplica) | `docs/matriz/matriz_987.csv` |",
        f"| IDs de `matriz_987.csv` asignados a capacidades | **{len(m_rows)} / {len(m_rows)}** (`0` sin asignar, `0` duplicados) | `docs/paridad/capacidades.csv` |",
        f"| Filas revisadas en código en `vinculos.csv` | **{v_rev['revisada']} / {len(v_rows)}** (`{v_real['real']}` reales con ficha, `{v_real['conectado']}` conectadas sin capturas, `{v_real['falta']}` faltan, `{v_real['simulado']}` simuladas, `{v_real['motor_sin_conectar']}` motor sin conectar, `{v_real['no_aplica']}` no aplica; `{v_rev['propuesta']}` pendientes de revisión) | `docs/matriz/vinculos.csv` |",
        f"| Capacidades funcionales frente a ON / GN6 / NT (secciones 1–17) | **{len(s01_17)}** (`{func_existing}` ya representadas en la matriz + `{func_new}` **NUEVAS**) | `docs/paridad/capacidades.csv` |",
        f"| Desglose por amplitud en rivales (secciones 1–17) | **{breadth[3]}** en las 3 apps · **{breadth[2]}** en 2 apps · **{breadth[1]}** en 1 app | `docs/paridad/capacidades.csv` |",
        f"| Opciones y personalizaciones de Ajustes (sección 18, dominio `SET`) | **{len(s18)}** (`CU-SET-001` a `CU-SET-{len(s18):03d}`) | `docs/paridad/adiciones_matriz.csv` |",
        f"| Total de filas nuevas propuestas en `Pendiente` | **{len(a_rows)}** (`{func_new}` funcionales + `{len(s18)}` de configuración) | `docs/paridad/adiciones_matriz.csv` |",
        f"| Agrupaciones de otras apps y `No aplica` (sección 19) | **{len(s19)}** capacidades (`{sum(len(c['ids_matriz'].split()) for c in s19)}` filas de `matriz_987.csv`) | `docs/paridad/capacidades.csv` |",
        "",
        "> [!WARNING]",
        "> Según las reglas 10 a 12 de `AGENTS.md`, «Conectado» en `vinculos.csv` significa que el código hace el trabajo y se alcanza desde la ventana, pero **carece todavía de capturas de verificación y de revisión independiente**, por lo que en `matriz_987.csv` permanece con `0` funciones aprobadas.",
        "",
        "---",
        "",
    ]

    by_sec: dict[str, list[dict[str, str]]] = collections.defaultdict(list)
    for cap in c_rows:
        by_sec[cap["capacidad_id"][:3]].append(cap)

    lines.extend([
        "### Desglose por sección (amplitud en rivales y brechas nuevas)",
        "",
        "| Sección | Total | En las 3 | En 2 | En 1 | En `matriz_987` | Filas **NUEVAS** |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ])
    for sec in sorted(SECTION_TITLES):
        caps = by_sec.get(sec, [])
        if not caps or sec == "S19":
            continue
        b3 = sum(1 for c in caps if int(c["on"]) + int(c["gn"]) + int(c["nt"]) == 3)
        b2 = sum(1 for c in caps if int(c["on"]) + int(c["gn"]) + int(c["nt"]) == 2)
        b1 = sum(1 for c in caps if int(c["on"]) + int(c["gn"]) + int(c["nt"]) == 1)
        n_new = sum(1 for c in caps if c["nueva"] == "1")
        n_old = len(caps) - n_new
        lines.append(
            f"| {SECTION_TITLES[sec]} | **{len(caps)}** | {b3} | {b2} | {b1} | {n_old} | {n_new} |"
        )
    lines.extend(["", "---", ""])

    for sec in sorted(SECTION_TITLES):
        caps = by_sec.get(sec, [])
        if not caps:
            continue
        lines.append(f"## {SECTION_TITLES[sec]}")
        lines.append("")
        if sec == "S19":
            lines.append("| ID | Dominio | Capacidad agrupada | Estado en CuadernU (`vinculos.csv`) | Filas en `matriz_987.csv` |")
            lines.append("|---|---|---|---|---|")
            for cap in caps:
                st_cell, m_cell = summarize_capability_status(cap, matrix_by_id, vinculos_by_id, add_by_cap)
                lines.append(f"| `{cap['capacidad_id']}` | `{cap['dominio']}` | {cap['nombre']} | {st_cell} | {m_cell} |")
        else:
            lines.append("| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |")
            lines.append("|---|---|:-:|:-:|:-:|---|---|")
            for cap in caps:
                st_cell, m_cell = summarize_capability_status(cap, matrix_by_id, vinculos_by_id, add_by_cap)
                on_m = "Sí" if cap["on"] == "1" else "—"
                gn_m = "Sí" if cap["gn"] == "1" else "—"
                nt_m = "Sí" if cap["nt"] == "1" else "—"
                lines.append(
                    f"| `{cap['capacidad_id']}` | {cap['nombre']} | {on_m} | {gn_m} | {nt_m} | {st_cell} | {m_cell} |"
                )
        lines.append("")

    return "\n".join(lines)


def cmd_generar(args: argparse.Namespace) -> int:
    cap_path = pathlib.Path(args.capacidades)
    add_path = pathlib.Path(args.adiciones)
    out_path = pathlib.Path(args.salida)

    errors, stats = validate_all(cap_path, add_path, doc_path=None)
    if errors:
        print(f"ERROR DE VALIDACIÓN PREVIA ({len(errors)} problema(s)):")
        for e in errors[:50]:
            print(f"  - {e}")
        return 1

    _, m_rows = load_csv(MATRIX_CSV)
    _, v_rows = load_csv(VINCULOS_CSV)
    _, c_rows = load_csv(cap_path)
    _, a_rows = load_csv(add_path)

    md = render_markdown(m_rows, v_rows, c_rows, a_rows)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    payload = md.encode("utf-8")
    for attempt in range(6):
        try:
            out_path.write_bytes(payload)
            break
        except OSError:
            if attempt == 5:
                raise
            time.sleep(0.08 * (attempt + 1))
    rel_out = out_path.relative_to(ROOT) if out_path.is_relative_to(ROOT) else out_path
    print(
        f"Generado {rel_out}: {stats['capabilities_total']} capacidades, "
        f"{stats['matrix_assigned']}/{stats['matrix_total']} IDs cubiertos, "
        f"{stats['additions_total']} adiciones en Pendiente."
    )
    return 0


def cmd_validar(args: argparse.Namespace) -> int:
    cap_path = pathlib.Path(args.capacidades).resolve()
    add_path = pathlib.Path(args.adiciones).resolve()
    if getattr(args, "doc", None):
        doc_path: pathlib.Path | None = pathlib.Path(args.doc).resolve()
    else:
        is_default = (cap_path == DEFAULT_CAP_CSV.resolve() and add_path == DEFAULT_ADD_CSV.resolve())
        doc_path = DEFAULT_DOC_MD if (is_default and DEFAULT_DOC_MD.is_file()) else None

    errors, stats = validate_all(cap_path, add_path, doc_path=doc_path)
    if errors:
        print(f"CATÁLOGO CON {len(errors)} PROBLEMA(S):")
        for e in errors[:60]:
            print(f"  - {e}")
        if len(errors) > 60:
            print(f"  ... +{len(errors) - 60} más")
        return 1

    print(
        f"CATÁLOGO VÁLIDO: {stats['matrix_assigned']}/{stats['matrix_total']} IDs asignados sin duplicados, "
        f"{stats['capabilities_total']} capacidades ({stats['capabilities_new']} nuevas), "
        f"{stats['additions_total']} adiciones sin choques de ID."
    )
    return 0


def cmd_resumen(args: argparse.Namespace) -> int:
    cap_path = pathlib.Path(args.capacidades)
    add_path = pathlib.Path(args.adiciones)
    errors, stats = validate_all(cap_path, add_path, doc_path=None)
    if errors:
        print(f"Catálogo inválido ({len(errors)} errores). Ejecuta 'validar'.")
        return 1
    _, c_rows = load_csv(cap_path)
    _, a_rows = load_csv(add_path)
    s01_17 = [c for c in c_rows if c["capacidad_id"][:3] not in ("S18", "S19")]
    by_app = collections.Counter(a["aplicacion"] for a in a_rows)
    print(
        f"Capacidades totales: {stats['capabilities_total']} | "
        f"Funcionales ON/GN6/NT: {len(s01_17)} | "
        f"Matriz cubierta: {stats['matrix_assigned']}/{stats['matrix_total']}"
    )
    print("Adiciones propuestas por origen:", dict(sorted(by_app.items())))
    return 0


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    for name in ("generar", "validar", "resumen"):
        p = sub.add_parser(name)
        p.add_argument("--capacidades", default=str(DEFAULT_CAP_CSV))
        p.add_argument("--adiciones", default=str(DEFAULT_ADD_CSV))
        if name == "generar":
            p.add_argument("--salida", default=str(DEFAULT_DOC_MD))
        if name == "validar":
            p.add_argument("--doc", default=None)

    args = ap.parse_args()
    dispatch = {
        "generar": cmd_generar,
        "validar": cmd_validar,
        "resumen": cmd_resumen,
    }
    return dispatch[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
