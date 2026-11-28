"""Contratos de fechas, persistencia y corrección del intensivo de reposición."""

import sys
import tempfile
import unittest
from datetime import date, timedelta
from pathlib import Path

import fitz
from fastapi.testclient import TestClient

RAIZ = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(RAIZ))

from tools.tutor_runtime.banco_api import Progreso
from tools.tutor_runtime.fisica3 import intensivo_reposicion as intensivo
from tools.tutor_runtime.fisica3 import registro
from tools.tutor_runtime.server import create_app


class TestIntensivo(unittest.TestCase):
    def test_calendario_tiene_48_bloques_con_pasos_y_ejercicios_validos(self):
        dias = intensivo.calendario()
        for i, d in enumerate(dias, start=1):
            self.assertEqual(date.fromisoformat(d["fecha"]), date(2026, 11, 27) + timedelta(days=i))
            self.assertEqual([b["id"] for b in d["bloques"]], [f"{i}-{j}" for j in range(1, 9)])
            for b in d["bloques"]:
                if b["tipo"] == "pizarra":
                    leccion = intensivo.filtrar_leccion_corte_20_5(registro.obtener(b["leccion"]).a_json())
                    self.assertIn(b["paso"], [p["n"] for p in leccion["pasos"]], b["id"])
        self.assertEqual(len(dias), 6)
        for dia, forma in ((4, "A"), (5, "B")):
            bloques = [b for b in dias[dia]["bloques"] if b["tipo"] == "evaluacion" and b["leccion"] == forma]
            self.assertEqual([b["parte"] for b in bloques], [0, 1, 2, 3])

    def test_reapertura_desde_disco_preserva_posicion_tiempo_y_tipo_de_apoyo(self):
        carpeta = RAIZ / "build" / "tutor-intensivo"
        carpeta.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=carpeta) as ruta:
            archivo = Path(ruta) / "progreso.json"
            p = Progreso(archivo)
            p.intensivo(dict(evento="bloque", id="1-5", activo=True, visto=True, segundos=51, posicion=4))
            p.intensivo(dict(evento="bloque", id="1-5", asistido=True, segundos=48, posicion=5, nota="Trabajo por tramos"))
            with self.assertRaises(ValueError):
                p.intensivo(dict(evento="bloque", id="1-5", segundos=80, posicion=900))
            estado, _ = Progreso(archivo).leer_intensivo()
            self.assertEqual(estado["bloque_activo"], "1-5")
            b = estado["bloques"]["1-5"]
            self.assertEqual((b["segundos"], b["posicion"], b["nota"]), (51, 5, "Trabajo por tramos"))
            self.assertTrue(b.get("visto") and b.get("asistido"))
            p.intensivo(dict(evento="bloque", id="1-5", hecho=True, pendiente=True))
            estado, _ = Progreso(archivo).leer_intensivo()
            self.assertNotIn("bloque_activo", estado)
            self.assertTrue(estado["bloques"]["1-5"]["pendiente"])

    def test_diagnostico_oculta_respuesta_y_refuerza_primer_error(self):
        p = Progreso(None)
        estado, _ = p.leer_intensivo()
        self.assertTrue(all("correcta" not in q for q in intensivo.diagnostico(estado)["reactivos"]))
        for id, opcion in (("signos", 0), ("despeje", 0), ("unidades", 2)):
            estado = p.intensivo(dict(evento="diagnostico", id=id, opcion=opcion))
        d = intensivo.diagnostico(estado)
        self.assertEqual(d["refuerzo"]["id"], "unidades-refuerzo")
        self.assertNotIn("correcta", d["refuerzo"])
        self.assertIn("50", d["refuerzo"]["ejemplo"])

    def test_formas_y_rubrica_solo_despues_de_entregar(self):
        casos = {
            "A": ("P1E26-1", "P2O26-6", "O26-3", "P1E26-9", "P2O26-9", "O26-9"),
            "B": ("P1E26-7", "P2O26-1", "O26-1", "P1O26-9", "SUF26-4", "Q107"),
        }
        for forma, ids in casos.items():
            with self.subTest(forma=forma):
                p = Progreso(None)

                def ver():
                    return intensivo.evaluacion(forma, *p.leer_intensivo())

                def evento(nombre, **kw):
                    return p.intensivo(dict(evento=nombre, id=forma, **kw))

                ev = ver()
                self.assertEqual(ev["maximo"], 30)
                self.assertEqual(tuple(q["id"] for q in ev["items"]), ids)
                self.assertEqual([q["parcial"] for q in ev["items"]], [1, 2, 3, 1, 2, 3])
                self.assertTrue(all("correcta" not in q and "rubrica" not in q for q in ev["items"]))
                with self.assertRaises(ValueError):
                    evento("rubrica", i=3, criterios=[2, 4, 2])
                for i, id in enumerate(ids[:3]):
                    evento("respuesta", i=i, entrada=registro.obtener(id).correcta)
                evento("respuesta", i=3, entrada="Cálculo con unidades")
                evento("entregar")
                self.assertEqual(ver()["puntos"], 6)
                for i in range(3, 6):
                    self.assertTrue(ver()["items"][i]["rubrica"]["resultado"])
                    evento("rubrica", i=i, criterios=[2, 4, 2])
                ev = ver()
                self.assertEqual(ev["items"][3]["entrada"], "Cálculo con unidades")
                self.assertTrue(ev["corregida"])
                self.assertEqual(ev["puntos"], 30)
                self.assertEqual(ev["vistas"], [])
                with self.assertRaises(ValueError):
                    evento("respuesta", i=3, entrada="Cambio después de entregar")

    def test_un_ejercicio_conocido_cuenta_como_repaso_y_se_congela_al_entregar(self):
        p = Progreso(None)
        p.intensivo(dict(evento="conocida", id="B", i=0))
        p.datos["lecciones"]["P2O26-1"] = {"paso": 2, "total": 3, "hecha": False, "veces": 0}
        p.anota("P2O26-1", 0, 3, False)
        p.anota("O26-1", 0, 3, False)
        p.intensivo(dict(evento="entregar", id="B"))
        p.anota("O26-1", 0, 3, False)
        ev = intensivo.evaluacion("B", *p.leer_intensivo())
        self.assertEqual(ev["vistas"], ["P1E26-7", "P2O26-1"])

    def test_aparece_el_formulario_oficial_cuando_llega_a_documentos(self):
        carpeta = RAIZ / "build" / "tutor-intensivo"
        carpeta.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=carpeta) as ruta:
            documentos = Path(ruta) / "Fisica_III" / "Documentos II - 2026"
            documentos.mkdir(parents=True)
            app = create_app({"repo_root": ruta, "telemetry_enabled": False,
                              "memory_db_path": ":memory:", "progreso_path": None})
            with TestClient(app) as c:
                self.assertIsNone(c.get("/api/intensivo").json()["formulario_reposicion"])
                pdf = documentos / "Ecuaciones_Reposición_II_2026.pdf"
                with fitz.open() as origen:
                    origen.new_page()
                    origen.save(pdf)
                enlace = c.get("/api/intensivo").json()["formulario_reposicion"]
                self.assertEqual(enlace, "/api/intensivo/formulario.pdf")
                respuesta = c.get(enlace)
                self.assertEqual(respuesta.status_code, 200)
                self.assertEqual(respuesta.headers["content-type"], "application/pdf")
                self.assertEqual(respuesta.content, pdf.read_bytes())


if __name__ == "__main__":
    unittest.main()
