// Prueba de punta a punta de las órdenes básicas de la ventana de CuadernU para Windows.
//
// Abre CuadernU.exe de verdad (ventana oculta, perfil temporal) y le manda cada orden por el mismo
// camino que los botones, el menú, Ctrl+K y los atajos (ExecuteToolbarCommand, más WM_KEYDOWN para
// Ctrl+Z y Ctrl+Y). Comprueba que cada una cambie el documento o la vista.
//
// Nació del fallo encontrado el 28-nov-2026: desde la separación de main_studio.cpp en la Fase 1
// (commit 54e1a94), Deshacer, Rehacer, Zoom, Añadir/Borrar/Rotar página, Página anterior/siguiente
// y Siguiente papel no hacían nada en la ventana, aunque las pruebas sin ventana pasaban. Si alguna de
// estas órdenes vuelve a quedarse sin efecto («ok» sin hacer nada), esta prueba falla.
//
// Uso: WindowCommandsTest <ruta de CuadernU.exe> <carpeta de trabajo dentro de build/>

#include "../app/studio_command_ids.hpp"
#include "../core/utf_conv.hpp"
#include "../mcp/mcp_gui_ipc.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace DocStudio::CmdIds;

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool cond, const std::string& what, const json& detail = json::object()) {
    ++g_checks;
    if (cond) {
        std::cout << "[OK] " << what << "\n";
    } else {
        std::cerr << "[FAIL] " << what << " " << detail.dump() << "\n";
        ++g_failures;
    }
}

struct Ventana {
    DocStudio::Mcp::McpGuiInstanceManager mgr;

    json Pedir(const json& req) {
        json resp;
        std::string err;
        if (!mgr.SendRequest(req, resp, "", 25000, &err)) {
            return json{ { "ok", false }, { "error", err } };
        }
        return resp;
    }
    json Estado() { return Pedir({ { "action", "get_state" } }); }
    json Orden(std::uint16_t id) { return Pedir({ { "action", "execute_command" }, { "command_id", id } }); }
    json Tecla(char vk, bool ctrl) { return Pedir({ { "action", "inject_key" }, { "vk", static_cast<int>(vk) }, { "ctrl", ctrl } }); }
};

std::size_t Objetos(const json& s) { return s.value("canvas_object_count", static_cast<std::size_t>(0)); }
std::size_t Paginas(const json& s) { return s.value("page_count", static_cast<std::size_t>(0)); }
std::size_t PaginaActiva(const json& s) { return s.value("active_page_index", static_cast<std::size_t>(0)); }
double Zoom(const json& s) { return (s.contains("camera") && s["camera"].is_object()) ? s["camera"].value("zoom", 0.0) : 0.0; }
std::string Aviso(const json& s) { return s.value("status_banner", std::string{}); }

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Uso: WindowCommandsTest <CuadernU.exe> <carpeta de trabajo>\n";
        return 2;
    }
    const std::wstring exeW = DocStudio::Utf8ToWide(argv[1]);
    const fs::path work = fs::path(DocStudio::Utf8ToWide(argv[2]));
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work / "perfil", ec);

    Ventana v;
    DocStudio::Mcp::LiveGuiInstanceInfo info;
    std::string err;
    if (!v.mgr.SpawnBackgroundGui(exeW, (work / "perfil").wstring(), 1280, 800, "porcelain", "canvas", true, info, &err)) {
        std::cerr << "[FAIL] No se pudo abrir CuadernU.exe: " << err << "\n";
        return 1;
    }

    // 1. Deshacer y rehacer, con el atajo y con el botón.
    const json s0 = v.Estado();
    Check(s0.value("ok", false), "la ventana responde", s0);
    const json trazo = v.Pedir({ { "action", "inject_stroke" },
                                 { "points", json::array({ json::array({ 120, 140 }), json::array({ 220, 180 }),
                                                           json::array({ 320, 150 }), json::array({ 420, 210 }) }) } });
    const json s1 = v.Estado();
    Check(trazo.value("ok", false) && Objetos(s1) == Objetos(s0) + 1, "se dibuja un trazo", s1);
    v.Tecla('Z', true);
    const json s2 = v.Estado();
    Check(Objetos(s2) == Objetos(s0), "Ctrl+Z quita el trazo", s2);
    v.Tecla('Y', true);
    const json s3 = v.Estado();
    Check(Objetos(s3) == Objetos(s1), "Ctrl+Y lo devuelve", s3);
    v.Orden(CMD_UNDO);
    const json s4 = v.Estado();
    Check(Objetos(s4) == Objetos(s0), "el botón Deshacer quita el trazo", s4);
    v.Orden(CMD_REDO);
    const json s5 = v.Estado();
    Check(Objetos(s5) == Objetos(s1), "el botón Rehacer lo devuelve", s5);

    // 2. Zoom alrededor del centro de la vista.
    const double z0 = Zoom(v.Estado());
    v.Orden(CMD_ZOOM_IN);
    const double z1 = Zoom(v.Estado());
    Check(z1 > z0 * 1.05, "Zoom + acerca", { { "antes", z0 }, { "despues", z1 } });
    v.Orden(CMD_ZOOM_OUT);
    const double z2 = Zoom(v.Estado());
    Check(z2 < z1 * 0.95, "Zoom − aleja", { { "antes", z1 }, { "despues", z2 } });
    v.Orden(CMD_ZOOM_IN);
    v.Orden(CMD_ZOOM_IN);
    v.Orden(CMD_ZOOM_RESET);
    const double z3 = Zoom(v.Estado());
    Check(std::fabs(z3 - 1.0) < 1e-6, "Zoom 100 % deja el zoom en 1", { { "zoom", z3 } });

    // 3. Páginas y papel.
    v.Orden(CMD_MODE_PDF);
    const json p0 = v.Estado();
    v.Orden(CMD_ADD_PAGE);
    const json p1 = v.Estado();
    Check(Paginas(p1) == Paginas(p0) + 1 && PaginaActiva(p1) == PaginaActiva(p0) + 1,
          "Añadir página agrega una y la deja activa", p1);
    v.Orden(CMD_PAGE_UP);
    const json p2 = v.Estado();
    Check(PaginaActiva(p2) + 1 == PaginaActiva(p1), "Página anterior", p2);
    v.Orden(CMD_PAGE_DOWN);
    const json p3 = v.Estado();
    Check(PaginaActiva(p3) == PaginaActiva(p2) + 1, "Página siguiente", p3);
    v.Orden(CMD_PAPER_NEXT);
    const json p4 = v.Estado();
    Check(Aviso(p4).find("papel") != std::string::npos, "Siguiente papel cambia el papel", p4);
    v.Orden(CMD_ROTATE_PAGE);
    const json p5 = v.Estado();
    Check(Aviso(p5).find("rotada") != std::string::npos, "Rotar página", p5);
    v.Orden(CMD_DEL_PAGE);
    const json p6 = v.Estado();
    Check(Paginas(p6) + 1 == Paginas(p1), "Borrar página quita una", p6);
    v.Orden(CMD_UNDO);
    const json p7 = v.Estado();
    Check(Paginas(p7) == Paginas(p1), "Deshacer devuelve la página borrada", p7);

    // 4. Red de seguridad: una orden sin caso propio en la ventana se ejecuta en el registro único
    //    en vez de quedarse callada (la voz del tutor no tiene caso propio en la ventana).
    v.Orden(CMD_TUTOR_VOICE_TOGGLE);
    const json r = v.Estado();
    Check(Aviso(r).find("Voz del tutor") != std::string::npos, "una orden sin caso propio no se queda callada", r);

    v.mgr.CloseAllBackgroundGuis();
    fs::remove_all(work, ec);
    std::cout << (g_checks - g_failures) << "/" << g_checks << " comprobaciones bien\n";
    return g_failures == 0 ? 0 : 1;
}
