#!/usr/bin/env python3
"""Reserva de zonas del repositorio para que dos agentes no editen lo mismo (AGENTS.md, regla 20).

Las reservas viven en .git/cuadernu_zonas.json (local, nunca se publica) y vencen solas.
El control de higiene rechaza los commits que tocan una zona reservada por otro agente; cada
agente se identifica con la variable de entorno CUADERNU_AGENTE.

Uso:
  python tools/zonas.py reservar studio/app --agente Claude --motivo "rediseño de la interfaz"
  python tools/zonas.py liberar studio/app --agente Claude
  python tools/zonas.py estado
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
ZONE_FILE_NAME = "cuadernu_zonas.json"
DEFAULT_HOURS = 12.0


def zones_file() -> pathlib.Path:
    out = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--git-common-dir"],
                         capture_output=True, text=True, check=True).stdout.strip()
    path = pathlib.Path(out)
    return (path if path.is_absolute() else ROOT / path) / ZONE_FILE_NAME


def person_key(s: str) -> str:
    return re.sub(r"[^a-z0-9]", "", (s or "").lower())


def normalize_zone(raw: str) -> str:
    zone = raw.replace("\\", "/").strip().strip("/")
    if not zone or zone.startswith("..") or pathlib.PurePosixPath(zone).is_absolute():
        raise SystemExit(f"Zona no válida: {raw!r}. Usa una ruta relativa a la raíz del repo, como studio/app.")
    if not (ROOT / zone).exists():
        raise SystemExit(f"La zona {zone} no existe en el repositorio.")
    return zone


def load() -> dict:
    path = zones_file()
    if not path.is_file():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    now = time.time()
    return {z: info for z, info in data.items() if isinstance(info, dict) and float(info.get("vence", 0)) >= now}


def save(zones: dict) -> None:
    zones_file().write_text(json.dumps(zones, ensure_ascii=False, indent=2), encoding="utf-8")


def overlapping(zones: dict, zone: str) -> list[str]:
    a = zone + "/"
    return [z for z in zones if (z + "/").startswith(a) or a.startswith(z + "/")]


def cmd_reservar(args) -> int:
    zone = normalize_zone(args.zona)
    zones = load()
    for other in overlapping(zones, zone):
        owner = zones[other].get("agente", "")
        if person_key(owner) != person_key(args.agente):
            until = time.strftime("%d-%m %H:%M", time.localtime(float(zones[other]["vence"])))
            print(f"No se puede: {other} ya la reservó {owner} hasta {until} ({zones[other].get('motivo', '')}).")
            return 1
    now = time.time()
    zones[zone] = {
        "agente": args.agente,
        "motivo": args.motivo or "",
        "desde": time.strftime("%Y-%m-%d %H:%M", time.localtime(now)),
        "vence": now + args.horas * 3600.0,
    }
    save(zones)
    print(f"Reservada {zone} para {args.agente} durante {args.horas:g} h.")
    return 0


def cmd_liberar(args) -> int:
    zone = normalize_zone(args.zona)
    zones = load()
    info = zones.get(zone)
    if not info:
        print(f"{zone} no estaba reservada.")
        return 0
    if person_key(info.get("agente", "")) != person_key(args.agente):
        print(f"No se puede: {zone} es de {info.get('agente')}. Solo quien la reservó la libera.")
        return 1
    del zones[zone]
    save(zones)
    print(f"Liberada {zone}.")
    return 0


def cmd_estado(_args) -> int:
    zones = load()
    if not zones:
        print("No hay zonas reservadas.")
        return 0
    for zone, info in sorted(zones.items()):
        until = time.strftime("%d-%m %H:%M", time.localtime(float(info["vence"])))
        print(f"{zone}: {info.get('agente')} desde {info.get('desde')} hasta {until} — {info.get('motivo', '')}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("reservar")
    r.add_argument("zona")
    r.add_argument("--agente", required=True)
    r.add_argument("--motivo", default="")
    r.add_argument("--horas", type=float, default=DEFAULT_HOURS)
    l = sub.add_parser("liberar")
    l.add_argument("zona")
    l.add_argument("--agente", required=True)
    sub.add_parser("estado")
    args = ap.parse_args()
    if getattr(args, "horas", 1.0) <= 0 or getattr(args, "horas", 1.0) > 24:
        raise SystemExit("Las reservas duran entre unos minutos y 24 horas.")
    return {"reservar": cmd_reservar, "liberar": cmd_liberar, "estado": cmd_estado}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
