#!/usr/bin/env python3
"""Genera studio/pdf/pdf_font_data.inc: los datos de fuentes que el lector de PDF propio
necesita para medir el texto sin depender de ninguna biblioteca externa en la app.

Contenido del archivo generado:
  - Anchos de glifo de las 14 fuentes estándar del PDF (de sus archivos AFM).
  - Codificaciones predefinidas: StandardEncoding, WinAnsiEncoding y MacRomanEncoding,
    más las codificaciones propias de Symbol y ZapfDingbats.
  - Lista de nombres de glifos de Adobe (nombre -> Unicode), con un pequeño suplemento
    de nombres de TeX.

Solo hace falta para regenerar el .inc (matplotlib trae los AFM y fontTools la lista de
glifos). La app compila con el .inc ya generado.

Uso:
  D:\\DevTools\\Python311\\python.exe tools/generar_datos_fuentes_pdf.py
"""

from __future__ import annotations

import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "studio" / "pdf" / "pdf_font_data.inc"

STD14 = [
    "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique",
    "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
    "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
    "Symbol", "ZapfDingbats",
]

# Nombres de TeX que no están en la lista de Adobe (los más comunes en apuntes de física).
TEX_SUPPLEMENT = {
    "summationtext": 0x2211, "summationdisplay": 0x2211,
    "integraltext": 0x222B, "integraldisplay": 0x222B,
    "contintegraltext": 0x222E, "contintegraldisplay": 0x222E,
    "producttext": 0x220F, "productdisplay": 0x220F,
    "coproducttext": 0x2210, "coproductdisplay": 0x2210,
    "uniontext": 0x22C3, "uniondisplay": 0x22C3,
    "intersectiontext": 0x22C2, "intersectiondisplay": 0x22C2,
    "radicalbig": 0x221A, "radicalBig": 0x221A, "radicalbigg": 0x221A, "radicalBigg": 0x221A,
    "radicalbt": 0x221A,
    "parenleftbig": 0x28, "parenrightbig": 0x29, "parenleftBig": 0x28, "parenrightBig": 0x29,
    "parenleftbigg": 0x28, "parenrightbigg": 0x29, "parenleftBigg": 0x28, "parenrightBigg": 0x29,
    "bracketleftbig": 0x5B, "bracketrightbig": 0x5D, "bracketleftBig": 0x5B, "bracketrightBig": 0x5D,
    "bracketleftbigg": 0x5B, "bracketrightbigg": 0x5D, "bracketleftBigg": 0x5B, "bracketrightBigg": 0x5D,
    "braceleftbig": 0x7B, "bracerightbig": 0x7D, "braceleftBig": 0x7B, "bracerightBig": 0x7D,
    "braceleftbigg": 0x7B, "bracerightbigg": 0x7D, "braceleftBigg": 0x7B, "bracerightBigg": 0x7D,
    "angbracketleft": 0x27E8, "angbracketright": 0x27E9,
    "dotlessj": 0x0237, "ff": 0xFB00, "ffi": 0xFB03, "ffl": 0xFB04,
    "epsilon1": 0x03F5, "theta1": 0x03D1, "pi1": 0x03D6, "rho1": 0x03F1, "sigma1": 0x03C2,
    "phi1": 0x03D5, "omega1": 0x03D6,
    "minus": 0x2212, "periodcentered": 0x00B7, "multiply": 0x00D7, "divide": 0x00F7,
    "arrowright": 0x2192, "arrowleft": 0x2190, "arrowup": 0x2191, "arrowdown": 0x2193,
    "arrowdblright": 0x21D2, "arrowdblleft": 0x21D0, "arrowboth": 0x2194, "arrowdblboth": 0x21D4,
    "lessequal": 0x2264, "greaterequal": 0x2265, "notequal": 0x2260, "approxequal": 0x2248,
    "similar": 0x223C, "proportional": 0x221D, "infinity": 0x221E, "partialdiff": 0x2202,
    "gradient": 0x2207, "nabla": 0x2207, "element": 0x2208, "owner": 0x220B,
    "angbracketleftbig": 0x27E8, "angbracketrightbig": 0x27E9,
    "vextendsingle": 0x2223, "vextenddouble": 0x2225, "bar": 0x007C, "bardbl": 0x2016,
    "hbar": 0x210F, "planckover2pi": 0x210F, "planckover2pi1": 0x210F,
}


# Glyphs left out of the generated tables: the one mapped to U+F8FF, the last private-use code
# point, which is a brand logo with no text meaning and is not allowed by the repository's word filter.
EXCLUDED_CODEPOINTS = {0xF8FF}


def read_afm(path: pathlib.Path, excluded: set[str]):
    metrics = {"widths": [], "builtin": {}, "ascender": None, "descender": None, "bbox": None}
    in_chars = False
    for line in path.read_text(encoding="latin-1").splitlines():
        if line.startswith("StartCharMetrics"):
            in_chars = True
            continue
        if line.startswith("EndCharMetrics"):
            in_chars = False
            continue
        if in_chars:
            code, width, name = None, None, None
            for part in line.split(";"):
                part = part.strip()
                if part.startswith("C "):
                    code = int(part[2:])
                elif part.startswith("WX "):
                    width = int(round(float(part[3:])))
                elif part.startswith("N "):
                    name = part[2:].strip()
            if name in excluded:
                continue
            if name is not None and width is not None:
                metrics["widths"].append((name, width))
                if code is not None and 0 <= code <= 255:
                    metrics["builtin"][code] = name
            continue
        if line.startswith("Ascender "):
            metrics["ascender"] = int(round(float(line.split()[1])))
        elif line.startswith("Descender "):
            metrics["descender"] = int(round(float(line.split()[1])))
        elif line.startswith("FontBBox "):
            metrics["bbox"] = [int(round(float(v))) for v in line.split()[1:5]]
    return metrics


def pick_cp(uvs: list[int]) -> int:
    for uv in uvs:
        if 0x0370 <= uv <= 0x03FF:
            return uv
    return uvs[0]


def main() -> int:
    try:
        import matplotlib
        from fontTools import agl
        from fontTools.encodings.StandardEncoding import StandardEncoding
    except ImportError as exc:  # pragma: no cover - solo al regenerar
        print(f"Falta un paquete para regenerar los datos: {exc}", file=sys.stderr)
        return 1

    # Nombre de glifo -> Unicode (lista de Adobe completa + nombres nuevos + suplemento TeX).
    name_to_cp: dict[str, int] = {}
    for name, uvs in agl.LEGACY_AGL2UV.items():
        name_to_cp[name] = pick_cp(list(uvs))
    for name, uv in agl.AGL2UV.items():
        name_to_cp.setdefault(name, uv)
    for name, uv in TEX_SUPPLEMENT.items():
        name_to_cp.setdefault(name, uv)
    # In physics notes "Delta" is the Greek letter (ΔT, ΔL), not U+2206 INCREMENT.
    name_to_cp["Delta"] = 0x0394
    excluded = {n for n, cp in name_to_cp.items() if cp in EXCLUDED_CODEPOINTS}
    for name in excluded:
        name_to_cp.pop(name)

    afm_dir = pathlib.Path(matplotlib.get_data_path()) / "fonts" / "pdfcorefonts"
    fonts = {name: read_afm(afm_dir / f"{name}.afm", excluded) for name in STD14}

    helv_names = {n for n, _ in fonts["Helvetica"]["widths"]}
    cp_to_names: dict[int, list[str]] = {}
    for name, cp in name_to_cp.items():
        cp_to_names.setdefault(cp, []).append(name)

    def name_for_cp(cp: int) -> str | None:
        cands = cp_to_names.get(cp, [])
        for n in sorted(cands):
            if n in helv_names:
                return n
        return sorted(cands)[0] if cands else None

    def encoding_from_codec(codec: str, overrides: dict[int, str]) -> list[str | None]:
        table: list[str | None] = [None] * 256
        for code in range(32, 256):
            if code in overrides:
                table[code] = overrides[code]
                continue
            try:
                ch = bytes([code]).decode(codec)
            except UnicodeDecodeError:
                continue
            if len(ch) != 1 or ord(ch) < 32 or 0x7F <= ord(ch) <= 0x9F:
                continue
            table[code] = name_for_cp(ord(ch))
        return table

    # PDF 1.7, anexo D: en WinAnsi los códigos sin usar por encima de 040 son «bullet»,
    # 0240 es «space» y 0255 es «hyphen». En MacRoman, 0312 es «space» y 0333 «currency».
    win_over = {0x7F: "bullet", 0x81: "bullet", 0x8D: "bullet", 0x8F: "bullet",
                0x90: "bullet", 0x9D: "bullet", 0xA0: "space", 0xAD: "hyphen"}
    win = encoding_from_codec("cp1252", win_over)
    mac = encoding_from_codec("mac_roman", {0xCA: "space", 0xDB: "currency"})
    std = [None if n == ".notdef" else n for n in StandardEncoding]

    def c_str(s: str | None) -> str:
        return "nullptr" if s is None else '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

    out: list[str] = []
    out.append("// GENERADO por tools/generar_datos_fuentes_pdf.py: no editar a mano.")
    out.append("// Anchos de las 14 fuentes estándar del PDF (AFM), codificaciones predefinidas")
    out.append("// y lista de nombres de glifos de Adobe (nombre -> Unicode) con suplemento TeX.")
    out.append("// Se incluye solo desde pdf_parser.cpp.")
    out.append("#pragma once")
    out.append("")
    out.append("namespace PdfFontData {")
    out.append("")
    out.append("struct GlyphWidth { const char* name; unsigned short width; };")
    out.append("struct AglEntry { const char* name; unsigned int cp; };")
    out.append("struct Std14Font {")
    out.append("    const char* name;")
    out.append("    short ascender;")
    out.append("    short descender;")
    out.append("    const GlyphWidth* glyphs;")
    out.append("    unsigned short glyphCount;")
    out.append("    const char* const* builtinEncoding; // 256 nombres o nullptr")
    out.append("};")
    out.append("")
    ident = {}
    for name in STD14:
        ident[name] = name.replace("-", "_")
        widths = sorted(fonts[name]["widths"], key=lambda t: t[0])
        out.append(f"inline constexpr GlyphWidth kWidths_{ident[name]}[] = {{")
        row = []
        for gname, w in widths:
            row.append(f"{{{c_str(gname)},{w}}}")
            if len(row) == 8:
                out.append("    " + ",".join(row) + ",")
                row = []
        if row:
            out.append("    " + ",".join(row) + ",")
        out.append("};")
    for name in ("Symbol", "ZapfDingbats"):
        table = [fonts[name]["builtin"].get(code) for code in range(256)]
        out.append(f"inline constexpr const char* kBuiltin_{ident[name]}[256] = {{")
        for i in range(0, 256, 8):
            out.append("    " + ",".join(c_str(n) for n in table[i:i + 8]) + ",")
        out.append("};")
    out.append("")
    out.append("inline constexpr Std14Font kStd14[] = {")
    for name in STD14:
        f = fonts[name]
        bbox = f["bbox"] or [0, -200, 1000, 800]
        asc = f["ascender"] if f["ascender"] is not None else bbox[3]
        desc = f["descender"] if f["descender"] is not None else bbox[1]
        enc = f"kBuiltin_{ident[name]}" if name in ("Symbol", "ZapfDingbats") else "nullptr"
        count = len(f["widths"])
        out.append(f"    {{{c_str(name)},{asc},{desc},kWidths_{ident[name]},{count},{enc}}},")
    out.append("};")
    out.append("")
    for label, table in (("Standard", std), ("WinAnsi", win), ("MacRoman", mac)):
        out.append(f"inline constexpr const char* k{label}Encoding[256] = {{")
        for i in range(0, 256, 8):
            out.append("    " + ",".join(c_str(n) for n in table[i:i + 8]) + ",")
        out.append("};")
    out.append("")
    agl_sorted = sorted(name_to_cp.items(), key=lambda t: t[0].encode("ascii"))
    out.append(f"// {len(agl_sorted)} nombres, ordenados por bytes ASCII para búsqueda binaria.")
    out.append("inline constexpr AglEntry kAgl[] = {")
    row = []
    for gname, cp in agl_sorted:
        row.append(f"{{{c_str(gname)},0x{cp:04X}u}}")
        if len(row) == 6:
            out.append("    " + ",".join(row) + ",")
            row = []
    if row:
        out.append("    " + ",".join(row) + ",")
    out.append("};")
    out.append("")
    out.append("} // namespace PdfFontData")
    out.append("")
    OUT.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"Escrito {OUT.relative_to(ROOT)}: {len(STD14)} fuentes, {len(agl_sorted)} nombres de glifo.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
