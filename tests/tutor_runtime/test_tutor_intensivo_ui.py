"""Prueba el recorrido intensivo y dibuja los 76 apoyos en Edge real."""

from contextlib import contextmanager
import json
from pathlib import Path
import socket
import sys
import threading
import time
import unittest
from uuid import uuid4

from playwright.sync_api import expect, sync_playwright
import uvicorn

RAIZ = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(RAIZ))

from tools.tutor_runtime.fisica3.reposicion_ii_2026 import ids_del_calendario
from tools.tutor_runtime.server import create_app

EVIDENCIA = RAIZ / "build" / "tutor-intensivo"
EDGE = Path(r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe")
PILOTOS = ("P1O26-8", "P2O26-8", "Q108", "O26-8")
AJUSTES_PRUEBA = """() => {
  const clave = 'tutor.ajustes.v2';
  const ajustes = JSON.parse(localStorage.getItem(clave) || '{}');
  localStorage.setItem(clave, JSON.stringify({ ...ajustes, narracion: false, plan: 'sprint6',
    letra: 'sistema', apoyo: true, memoriaViva: false, aprenderDeVerdad: false }));
}"""


@contextmanager
def servidor(destino):
    app = create_app({
        "session_token": "comprobacion-local-del-intensivo",
        "repo_root": str(RAIZ),
        "telemetry_enabled": False,
        "memory_db_path": ":memory:",
        "progreso_path": str(destino / "progreso.json"),
    })
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        puerto = s.getsockname()[1]
    base = f"http://127.0.0.1:{puerto}"
    ficha = "comprobacion-local-del-intensivo"
    runtime = uvicorn.Server(uvicorn.Config(app, host="127.0.0.1", port=puerto, log_level="warning"))
    t = threading.Thread(target=runtime.run, daemon=True)
    t.start()
    try:
        plazo = time.monotonic() + 18
        while not runtime.started and time.monotonic() < plazo:
            time.sleep(0.07)
        assert runtime.started, "El motor local no inició"
        yield base, ficha
    finally:
        runtime.should_exit = True
        t.join(timeout=10)


def iniciar(page):
    page.wait_for_function("() => window.__tutor?.banco.listo", timeout=30000)
    expect(page.locator(".hoy-hero .intensivo-principal")).to_be_visible(timeout=15000)


def seleccionar_bloque(page, id):
    dia, turno = map(int, id.split("-"))
    plan = page.locator("details.agenda-calendario")
    if not plan.evaluate("d => d.open"):
        plan.locator(":scope > summary").click()
    detalle = plan.locator(":scope > details").nth(dia - 1)
    if not detalle.evaluate("d => d.open"):
        detalle.locator(":scope > summary").click()
    detalle.locator("li > button").nth(turno - 1).click()
    expect(page.locator(f"[data-bloque='{id}']")).to_be_visible(timeout=13000)


def abrir_leccion(page, id, mostrar=True):
    ok = page.evaluate("id => window.__tutor.acciones.abrir(id, {corte:'20.5', reproducir:false})", id)
    assert ok, f"Fallo al abrir {id}"
    if mostrar:
        page.evaluate("() => window.__tutor.lateral.abrir(true)")
    return page.locator(".apoyo-interactivo")


def esperar_medida(page, texto):
    expect(page.locator(".v3d-medidas")).to_contain_text(texto)
    return page.locator(".v3d-medidas").inner_text()


def probar_casos_piloto(page, carpeta):
    visual = abrir_leccion(page, "P1O26-8")
    escena = visual.locator(".visual-3d")
    cam = escena.locator("canvas.v3d-canvas")
    esperar_medida(page, "0,141")
    mediciones = []
    for id in ("frontal", "lateral", "perspectiva"):
        anterior = cam.get_attribute("data-cam")
        escena.locator(f"[data-camara='{id}']").click()
        expect(escena.locator(f"[data-camara='{id}']")).to_have_attribute("aria-pressed", "true")
        page.wait_for_function("ant => document.querySelector('canvas.v3d-canvas').dataset.cam !== ant", arg=anterior)
        mediciones.append(escena.locator(".v3d-medidas").inner_text())
    assert len(set(mediciones)) == 1, mediciones
    angulo = cam.get_attribute("data-cam")
    cam.press("ArrowRight")
    page.wait_for_function("ant => document.querySelector('canvas.v3d-canvas').dataset.cam !== ant", arg=angulo)
    mover = escena.get_by_role("button", name="Animar", exact=True)
    expect(mover).to_be_visible()
    deslizador = escena.locator("input[type=range]").first
    v0 = deslizador.input_value()
    mover.click()
    page.wait_for_function("v => document.querySelector('.v3d-mandos input').value !== v", arg=v0)
    escena.get_by_role("button", name="Pausar", exact=True).click()
    v1 = deslizador.input_value()
    page.wait_for_timeout(430)
    assert deslizador.input_value() == v1
    visual.locator("[data-apoyo-seccion='piden']").click()
    visual.get_by_role("button", name="Ir al paso").click()
    page.wait_for_function("() => window.__tutor.rep.lec.pasos[window.__tutor.rep.i].n === 3")
    page.screenshot(path=str(carpeta / "P1O26-8.png"))

    visual = abrir_leccion(page, "P2O26-8")
    visual.locator("[data-apoyo-seccion='datos']").click()
    datos = page.evaluate("() => window.__tutor.rep.lec.apoyo_visual.datos")
    idx, dato = next((i, d) for i, d in enumerate(datos) if "64" in d["texto"] and "kPa" in d["texto"])
    visual.get_by_role("combobox").select_option(str(idx))
    visual.get_by_role("button", name="Señalar en el enunciado").click()
    expect(page.locator(f".origen-temporal[data-fuente='{dato['id']}']")).to_be_attached()
    visual.locator("[data-apoyo-seccion='piden']").click()
    visual.get_by_role("combobox").select_option(label="Inciso D")
    expect(visual.locator(".apoyo-consigna")).to_contain_text("glicerina")
    assert page.evaluate("window.__tutor.lateral.visual.escena.foco") == "C"
    visual.get_by_role("button", name="Ir al paso").click()
    page.wait_for_function("() => window.__tutor.rep.lec.pasos[window.__tutor.rep.i].n === 9")
    page.screenshot(path=str(carpeta / "P2O26-8.png"))

    visual = abrir_leccion(page, "Q108")
    mini = visual.locator(".v3d-mini2d")
    expect(mini).to_have_attribute("data-volumen", "2")
    expect(mini).to_have_attribute("data-presion", "200")
    esperar_medida(page, "p = 200,0 kPa")
    deslizador = visual.locator(".v3d-mandos input").first
    deslizador.fill("0.5")
    expect(mini).to_have_attribute("data-volumen", "5.25")
    expect(mini).to_have_attribute("data-presion", "150")
    esperar_medida(page, "p = 150,0 kPa")
    recorte = page.evaluate("() => window.__tutor.rep.lec.recorte")
    assert recorte and recorte.get("palabras"), "Q108 debe tener recorte del original"
    assert not any("entrop" in str(p).casefold() for p in recorte["palabras"])
    visual.locator("[data-apoyo-seccion='piden']").click()
    assert visual.get_by_role("combobox").locator("option").all_text_contents() == ["Inciso A", "Inciso B", "Inciso C"]
    visual.get_by_role("button", name="Ver enunciado", exact=True).click()
    expect(page.locator("#panel-enunciado img")).to_be_visible()
    page.screenshot(path=str(carpeta / "Q108-enunciado.png"))
    page.get_by_role("tab", name="Visual", exact=True).click()
    page.screenshot(path=str(carpeta / "Q108.png"))

    visual = abrir_leccion(page, "O26-8")
    deslizador = visual.locator(".v3d-mandos input").first
    deslizador.fill("0")
    cara = esperar_medida(page, "0,0113")
    deslizador.fill("0.5")
    centro = esperar_medida(page, "0,0314")
    assert cara != centro
    visual.locator("[data-apoyo-seccion='piden']").click()
    visual.get_by_role("button", name="Ir al paso").click()
    page.wait_for_function("() => window.__tutor.rep.lec.pasos[window.__tutor.rep.i].n === 4")
    page.screenshot(path=str(carpeta / "O26-8.png"))
    return {"resorte": mediciones[0], "manometro": dato, "corte_esfera": [cara, centro]}


def probar_reanudacion_y_prueba(page, carpeta):
    iniciar(page)
    expect(page.locator(".hoy-hero button")).to_have_count(1)
    expect(page.locator("#consola")).to_be_hidden()
    page.get_by_role("button", name="Empezar bloque").click()
    bloque = page.locator("[data-bloque='1-1']")
    expect(bloque).to_be_visible()
    page.screenshot(path=str(carpeta / "agenda.png"))
    bloque.get_by_role("button", name="Abrir preguntas").click()
    dlg = page.get_by_role("dialog", name="Diagnóstico rápido de bases")
    expect(dlg.locator(".quiz")).to_have_count(1)
    dlg.locator(".quiz button").nth(1).click()
    expect(dlg.locator(".quiz button.mal")).to_be_visible()
    dlg.get_by_role("button", name="Siguiente pregunta").click()
    expect(dlg.locator(".quiz")).to_have_count(1)
    dlg.get_by_role("button", name="Cerrar", exact=True).click()
    bloque.get_by_role("button", name="Terminar bloque").click()
    expect(page.locator(".agenda-estado")).to_contain_text("Pausa de cinco minutos")
    page.get_by_role("button", name="Omitir pausa").click()
    expect(page.locator(".agenda-estado")).to_contain_text("Terminó la pausa")
    seleccionar_bloque(page, "1-3")
    page.get_by_role("button", name="Ver ejemplo").click()
    expect(dlg.locator(".ciega-enun")).to_contain_text("mitades")
    expect(dlg.locator(".quiz")).to_have_count(0)
    dlg.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "1-4")
    page.get_by_role("button", name="Abrir preguntas").click()
    expect(dlg.locator(".quiz")).to_have_count(1)
    dlg.locator(".quiz button").nth(1).click()
    expect(dlg.locator(".quiz button.bien")).to_be_visible()
    dlg.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "1-5")
    bloque = page.locator("[data-bloque='1-5']")
    bloque.get_by_role("button", name="Empezar tiempo").click()
    expect(bloque.locator(".agenda-tiempo")).not_to_have_text("15:00")
    bloque.get_by_role("button", name="Pausar tiempo").click()
    saldo = bloque.locator(".agenda-tiempo").inner_text()
    bloque.get_by_role("button", name="Abrir ejercicio").click()
    page.wait_for_function("() => window.__tutor.rep.lec?.id === 'Q108' && window.__tutor.rep.i === 0")
    page.locator("#progreso-puntos button").nth(3).click()
    expect(page.locator("#progreso-txt")).to_contain_text("Paso 4")
    page.get_by_role("button", name="Volver al bloque").click()
    expect(bloque.locator(".agenda-tiempo")).to_have_text(saldo)
    page.wait_for_function("() => window.__tutor.agenda.estado['1-5'].posicion === 4")
    page.reload(wait_until="domcontentloaded")
    iniciar(page)
    boton = page.get_by_role("button", name="Retomar bloque")
    expect(boton).to_have_attribute("data-bloque-hoy", "1-5")
    boton.click()
    bloque.get_by_role("button", name="Abrir ejercicio").click()
    expect(page.locator("#progreso-txt")).to_contain_text("Paso 4")
    page.get_by_role("button", name="Volver al bloque").click()
    seleccionar_bloque(page, "5-5")
    page.get_by_role("button", name="Abrir enunciado").click()
    a = page.locator("dialog[data-miniprueba='A'][open]")
    expect(a.locator("[data-reactivo]")).to_have_count(3)
    expect(a.locator(".sim-feed, .rubrica-fila")).to_have_count(0)
    expect(a.get_by_role("button", name="Entregar miniprueba A")).to_have_count(0)
    primero = a.locator("[data-reactivo]").first
    primero.locator(".opcion").first.click()
    primero.get_by_role("checkbox", name="Ya vi la solución").check()
    expect(primero).to_contain_text("Cuenta como repaso")
    primero.get_by_text("Hoja del parcial 1", exact=True).click()
    expect(primero.get_by_role("img", name="Hoja del parcial 1")).to_be_visible()
    a.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "5-6")
    page.get_by_role("button", name="Abrir enunciado").click()
    borrador = "Mi planteo de A con unidades"
    a.get_by_role("textbox").fill(borrador)
    a.get_by_role("button", name="Cerrar", exact=True).click()
    page.get_by_role("button", name="Abrir enunciado").click()
    expect(a.get_by_role("textbox")).to_have_value(borrador)
    expect(a.locator(".rubrica-fila")).to_have_count(0)
    page.screenshot(path=str(carpeta / "miniprueba-sin-solucion.png"))
    a.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "5-8")
    page.get_by_role("button", name="Abrir enunciado").click()
    a.get_by_role("button", name="Entregar miniprueba A").click()
    expect(a.locator(".rubrica-fila")).to_have_count(1)
    a.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "6-5")
    page.get_by_role("button", name="Abrir corrección").click()
    expect(a.get_by_role("textbox").first).to_have_value(borrador)
    expect(a.get_by_role("textbox").first).to_be_disabled()
    criterios = a.locator(".rubrica-fila").first.get_by_role("combobox")
    for i, valor in enumerate(("2", "4", "2")):
        criterios.nth(i).select_option(valor)
    a.get_by_role("button", name="Guardar puntaje").first.click()
    expect(a.get_by_role("button", name="Guardar puntaje").first).to_be_disabled()
    expect(a.locator(".ciega-nota").first).to_contain_text("Repaso con ejercicios conocidos")
    page.screenshot(path=str(carpeta / "miniprueba-corregida.png"))
    a.get_by_role("button", name="Cerrar", exact=True).click()
    seleccionar_bloque(page, "6-1")
    page.get_by_role("button", name="Abrir enunciado").click()
    b = page.locator("dialog[data-miniprueba='B'][open]")
    expect(b.locator("[data-reactivo]")).to_have_count(3)
    expect(b.locator(".sim-feed, .rubrica-fila")).to_have_count(0)
    b.get_by_role("button", name="Cerrar", exact=True).click()


def probar_censo(page):
    ids = list(dict.fromkeys([*PILOTOS, *ids_del_calendario()]))
    resultados = []
    for id in ids:
        apoyo = abrir_leccion(page, id)
        expect(apoyo.locator("canvas").first).to_be_visible()
        page.wait_for_function("""() => {
          const v = window.__tutor.lateral.visual;
          return v?.activa?.canvas && !(v.activa.sucio) && v.activa.canvas.width > 50;
        }""", timeout=7500)
        dato = page.evaluate("""() => {
          const { rep, lateral } = window.__tutor;
          const v = lateral.visual;
          const c = v.activa.canvas;
          const m = document.createElement('canvas');
          m.width = 80; m.height = 48;
          const x = m.getContext('2d');
          x.drawImage(c, 0, 0, m.width, m.height);
          const a = x.getImageData(0, 0, m.width, m.height).data;
          let pixeles = 0;
          for (let i = 0; i < a.length; i += 4) if (
            Math.abs(a[i]-a[0])+Math.abs(a[i+1]-a[1])+Math.abs(a[i+2]-a[2])+Math.abs(a[i+3]-a[3]) > 20
          ) pixeles++;
          const ids = new Set(rep.lec.pasos.map(p => p.n));
          return { id: rep.lec.id, motor: v.info.motor, modelo: v.info.modelo,
            recorte: Boolean(rep.lec.recorte), pixeles,
            parado: v.activa.es3D ? !v.activa.enMarcha : v.activa.pausado,
            listo: !v.activa.sinWebGL,
            incisos: v.info.piden.map(p => [p.id, p.paso, ids.has(p.paso), Boolean(p.instruccion)]) };
        }""")
        assert dato["listo"] and dato["parado"] and dato["pixeles"] > 40, dato
        assert dato["incisos"] and all(fila[2] and fila[3] for fila in dato["incisos"]), dato
        resultados.append(dato)
    assert len(resultados) == 76
    return resultados


@unittest.skipUnless(EDGE.is_file(), "Se requiere la instalación local de Edge")
class TestTutorIntensivoEdge(unittest.TestCase):
    def test_agenda_minipruebas_y_76_visuales(self):
        carpeta = EVIDENCIA / ("edge-" + uuid4().hex[:8])
        carpeta.mkdir(parents=True)
        print(f"\nEvidencia Edge: {carpeta}", flush=True)
        errores = []
        externas = []
        with servidor(carpeta) as (base, ficha), sync_playwright() as p:
            browser = p.chromium.launch(executable_path=str(EDGE), headless=True, args=[
                "--use-gl=angle", "--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--disable-background-networking",
            ])
            try:
                ctx = browser.new_context(viewport={"width": 1430, "height": 920}, reduced_motion="no-preference")
                ctx.add_init_script(f"({AJUSTES_PRUEBA})()")

                def red(route):
                    if route.request.url.startswith((base + "/", "data:", "blob:")):
                        return route.continue_()
                    externas.append(route.request.url.split('?')[0])
                    return route.abort()

                ctx.route("**/*", red)
                page = ctx.new_page()
                page.on("pageerror", lambda e: errores.append(str(e)))
                page.goto(f"{base}/?port={base.rsplit(':', 1)[-1]}&token={ficha}", wait_until="domcontentloaded")
                probar_reanudacion_y_prueba(page, carpeta)
                pilotos = probar_casos_piloto(page, carpeta)
                censo = probar_censo(page)
            finally:
                browser.close()
        (carpeta / "resultado.json").write_text(json.dumps({"pilotos": pilotos, "censo": censo,
            "errores": errores, "red_externa": externas}, indent=2, ensure_ascii=False), encoding="utf-8")
        self.assertEqual(errores, [])
        self.assertEqual(externas, [])


if __name__ == "__main__":
    unittest.main()
