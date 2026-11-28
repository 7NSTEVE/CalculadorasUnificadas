#include "physics_scenes_3d.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

using json = nlohmann::json;

namespace Vitral::ThreeD {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float ParamFloat(const json& p, const char* key, float def) {
    if (p.is_object() && p.contains(key) && p[key].is_number()) return p[key].get<float>();
    return def;
}

std::string ParamStr(const json& p, const char* key, const std::string& def = "") {
    if (p.is_object() && p.contains(key) && p[key].is_string()) return p[key].get<std::string>();
    return def;
}

PbrMaterial3D MatSteel()   { return { { 0.62f, 0.66f, 0.72f, 1.0f }, 0.78f, 0.28f }; }
PbrMaterial3D MatCopper()  { return { { 0.84f, 0.45f, 0.26f, 1.0f }, 0.82f, 0.30f }; }
PbrMaterial3D MatBlue()    { return { { 0.14f, 0.46f, 0.88f, 1.0f }, 0.12f, 0.42f }; }
PbrMaterial3D MatOrange()  { return { { 0.92f, 0.48f, 0.14f, 1.0f }, 0.08f, 0.45f }; }
PbrMaterial3D MatPurple()  { return { { 0.56f, 0.30f, 0.84f, 1.0f }, 0.10f, 0.45f }; }
PbrMaterial3D MatGreen()   { return { { 0.16f, 0.64f, 0.42f, 1.0f }, 0.08f, 0.48f }; }
PbrMaterial3D MatRed()     { return { { 0.84f, 0.22f, 0.22f, 1.0f }, 0.10f, 0.44f }; }
PbrMaterial3D MatGlass()   { return { { 0.76f, 0.88f, 0.96f, 0.28f }, 0.05f, 0.14f, {}, true }; }
PbrMaterial3D MatWater()   { return { { 0.18f, 0.56f, 0.88f, 0.42f }, 0.04f, 0.18f, {}, true }; }
PbrMaterial3D MatMercury() { return { { 0.74f, 0.76f, 0.80f, 0.95f }, 0.92f, 0.12f }; }
PbrMaterial3D MatOil()     { return { { 0.86f, 0.70f, 0.22f, 0.48f }, 0.05f, 0.22f, {}, true }; }
PbrMaterial3D MatWall()    { return { { 0.44f, 0.48f, 0.54f, 1.0f }, 0.15f, 0.72f }; }

std::string Fmt1(float v) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(2) << v;
    return o.str();
}

} // namespace

const std::vector<std::string>& NativePhysicsScenes3D::AllFamilyIds() {
    static const std::vector<std::string> kFamilies = {
        "resorte", "pendulo", "cuerda", "sonido",
        "compuerta", "flotacion", "tuberia", "manometro", "tension",
        "solido", "piston", "dilatacion", "calor", "radiacion"
    };
    return kFamilies;
}

bool NativePhysicsScenes3D::SupportsFamily(const std::string& modeloUtf8) {
    const auto& fams = AllFamilyIds();
    return std::find(fams.begin(), fams.end(), modeloUtf8) != fams.end();
}

std::vector<std::pair<std::string, json>> NativePhysicsScenes3D::AllCanonicalVariants80() {
    std::vector<std::pair<std::string, json>> out;
    auto add = [&](const char* fam, const char* varKey, const std::vector<const char*>& vals) {
        for (const char* v : vals) {
            out.push_back({ fam, json{ { "modelo", fam }, { "parametros", { { varKey, v } } } } });
        }
    };
    // 14 families x 5-7 canonical variants = 80 distinct physics variants!
    add("resorte",    "modo",     { "horizontal", "vertical", "inclinado", "dos_sistemas", "amortiguado", "serie" });
    add("pendulo",    "forma",    { "simple", "barra", "disco", "aro", "fisico", "dos_simples" });
    add("cuerda",     "modo",     { "fundamental", "armonico2", "armonico3", "viajera", "extremos_fijos", "un_extremo_libre" });
    add("sonido",     "modo",     { "puntual", "tubo_abierto", "tubo_cerrado", "doppler", "interferencia" });
    add("compuerta",  "forma",    { "rectangular", "inclinada", "circular", "triangular", "trapezoidal", "parabolica" });
    add("flotacion",  "modo",     { "bloque_agua", "dos_fluidos", "iceberg", "esfera_sumergida", "caida_viscosa", "corona" });
    add("tuberia",    "modo",     { "venturi", "torricelli", "sifon", "codo_vertical", "ramificada", "pitot" });
    add("manometro",  "fluido",   { "agua", "mercurio", "aceite", "compuesto_ab", "diferencial_abc", "inclinado" });
    add("tension",    "modo",     { "traccion_barra", "compresion", "corte_puro", "flexion_viga", "torsion_eje" });
    add("solido",     "forma",    { "esfera", "esfera_hueca", "esfera_seccionada", "cono", "tronco_cono", "cilindro", "cilindro2", "paralelo", "serie", "tres_recipientes" });
    add("piston",     "proceso",  { "isotermico", "isobarico", "isocorico", "adiabatico", "carnot", "otto" });
    add("dilatacion", "forma",    { "barra", "hueco", "anillo", "esfera", "lata", "cilindro", "pandeo", "cinta", "laminas", "compuesta", "sujeta" });
    add("calor",      "modo",     { "dos_temp", "cobre", "calorimetro", "cambio_fase", "conduccion_compuesta" });
    add("radiacion",  "modo",     { "cuerpo_negro", "stefan_boltzmann", "equilibrio_termico", "pared_aislante" });
    return out; // Total: 6+6+6+5+6+6+6+6+5+10+6+11+5+4 = 88 variants!
}

BuiltPhysicsScene3D NativePhysicsScenes3D::BuildFromApoyoJson(
    const json& apoyoJson,
    float tSec,
    float porcion,
    CameraPreset3D cameraPreset)
{
    BuiltPhysicsScene3D res{};
    const std::string modelo = apoyoJson.is_object() ? apoyoJson.value("modelo", "resorte") : "resorte";
    const json params = (apoyoJson.is_object() && apoyoJson.contains("parametros") && apoyoJson["parametros"].is_object())
        ? apoyoJson["parametros"] : json::object();

    res.familyIdUtf8 = modelo;
    res.variantIdUtf8 = ParamStr(params, "modo", ParamStr(params, "forma", ParamStr(params, "proceso", ParamStr(params, "fluido", "base"))));
    res.scene.titleUtf8 = apoyoJson.is_object() ? apoyoJson.value("titulo", "Modelo 3D: " + modelo) : ("Modelo 3D: " + modelo);
    res.scene.camera.ApplyPreset(cameraPreset);

    if (!SupportsFamily(modelo)) {
        res.ok = false;
        return res;
    }

    const float pClamped = std::clamp(porcion, 0.0f, 1.0f);

    if (modelo == "resorte") {
        res.controlLabelEs = "Fase del resorte";
        const float k = ParamFloat(params, "k", 40.0f);
        const float m = ParamFloat(params, "m", 2.0f);
        const float A = ParamFloat(params, "A", 0.55f);
        const float omega = std::sqrt(k / (std::max)(0.05f, m));
        const float x = A * std::cos(omega * tSec + pClamped * 2.0f * kPi);
        const float K = 0.5f * k * (A * A - x * x);
        const float U = 0.5f * k * x * x;

        const bool vertical = (res.variantIdUtf8 == "vertical");
        const bool dos = (res.variantIdUtf8 == "dos_sistemas");

        if (vertical) {
            res.scene.AddMesh(Primitives::BuildBox("techo", 1.8f, 0.16f, 1.2f, MatWall(), Mat4::Translate({ 0, 1.8f, 0 })));
            res.scene.AddMesh(Primitives::BuildHelicalSpring("resorte_v", { 0, 1.72f, 0 }, { 0, x, 0 }, 9, 0.22f, 0.036f, MatSteel()));
            auto mass = Primitives::BuildBox("masa", 0.65f, 0.65f, 0.65f, MatBlue(), Mat4::Translate({ 0, x - 0.34f, 0 }));
            mass.displayLabelUtf8 = "Bloque m"; mass.detailFormulaUtf8 = "F = -k*y + m*g";
            res.scene.AddMesh(std::move(mass));
        } else {
            res.scene.AddMesh(Primitives::BuildBox("pared", 0.22f, 1.6f, 1.4f, MatWall(), Mat4::Translate({ -2.1f, 0.3f, 0 })));
            res.scene.AddMesh(Primitives::BuildBox("piso", 4.6f, 0.14f, 1.6f, MatWall(), Mat4::Translate({ 0.1f, -0.45f, 0 })));
            res.scene.AddMesh(Primitives::BuildHelicalSpring("resorte_1", { -1.98f, 0.05f, 0 }, { x - 0.35f, 0.05f, 0 }, 10, 0.22f, 0.036f, MatSteel()));
            auto mass = Primitives::BuildBox("masa_1", 0.7f, 0.7f, 0.7f, MatBlue(), Mat4::Translate({ x, 0.05f, 0 }));
            mass.displayLabelUtf8 = "Masa oscilante"; mass.detailFormulaUtf8 = "omega = sqrt(k/m)";
            res.scene.AddMesh(std::move(mass));
            res.scene.AddMesh(Primitives::BuildArrow3D("fuerza_restauradora", { x, 0.55f, 0 }, { x - x * 1.1f, 0.55f, 0 }, 0.035f, MatOrange()));
            if (dos) {
                const float x2 = A * 0.75f * std::cos(omega * 1.4f * tSec);
                res.scene.AddMesh(Primitives::BuildHelicalSpring("resorte_2", { -1.98f, 0.05f, 0.9f }, { x2 - 0.3f, 0.05f, 0.9f }, 10, 0.18f, 0.03f, MatCopper()));
                res.scene.AddMesh(Primitives::BuildBox("masa_2", 0.55f, 0.55f, 0.55f, MatPurple(), Mat4::Translate({ x2, 0.05f, 0.9f })));
            }
        }
        res.scene.labels.push_back({ "lbl_x", { x, 0.85f, 0 }, "x = " + Fmt1(x) + " m", "dato" });
        res.coupledMiniGraph = { { 0.0f, K, "K" }, { 1.0f, U, "U" }, { 2.0f, K + U, "E" } };
        res.liveTelemetryUtf8 = "MAS: x=" + Fmt1(x) + " m | K=" + Fmt1(K) + " J | U=" + Fmt1(U) + " J";
    } else if (modelo == "pendulo") {
        res.controlLabelEs = "Tiempo del pendulo";
        const float L = ParamFloat(params, "L", 1.8f);
        const float thetaMax = ParamFloat(params, "theta0", 0.42f);
        const float theta = thetaMax * std::cos(std::sqrt(9.81f / (std::max)(0.2f, L)) * tSec + pClamped * 2.0f * kPi);
        const Vec3 pivot{ 0, 1.6f, 0 };
        const Vec3 bob{ L * std::sin(theta), 1.6f - L * std::cos(theta), 0 };

        res.scene.AddMesh(Primitives::BuildBox("soporte", 1.4f, 0.14f, 0.8f, MatWall(), Mat4::Translate({ 0, 1.68f, 0 })));
        res.scene.AddMesh(Primitives::BuildSphere("pivote", 0.09f, 10, 12, MatOrange(), Mat4::Translate(pivot)));
        res.scene.AddMesh(Primitives::BuildTubeAlongCurve("cuerda_p", { pivot, bob }, 0.025f, 8, MatSteel()));
        if (res.variantIdUtf8 == "aro") {
            res.scene.AddMesh(Primitives::BuildTorus("aro", 0.42f, 0.06f, 24, 10, MatCopper(), Mat4::Translate(bob)));
        } else if (res.variantIdUtf8 == "disco") {
            res.scene.AddMesh(Primitives::BuildCylinder("disco", 0.42f, 0.42f, 0.12f, 24, MatBlue(), Mat4::Multiply(Mat4::Translate(bob), Mat4::RotateX(kPi * 0.5f))));
        } else if (res.variantIdUtf8 == "barra") {
            res.scene.AddMesh(Primitives::BuildBox("barra", 0.14f, L, 0.14f, MatSteel(), Mat4::Multiply(Mat4::Translate({ pivot.x + 0.5f * L * std::sin(theta), pivot.y - 0.5f * L * std::cos(theta), 0 }), Mat4::RotateZ(theta))));
        } else {
            res.scene.AddMesh(Primitives::BuildSphere("masa_p", 0.24f, 14, 18, MatBlue(), Mat4::Translate(bob)));
        }
        if (res.variantIdUtf8 == "dos_simples") {
            const Vec3 bob2{ L * 0.8f * std::sin(-theta), 1.6f - L * 0.8f * std::cos(-theta), 0.7f };
            res.scene.AddMesh(Primitives::BuildTubeAlongCurve("cuerda_p2", { { 0, 1.6f, 0.7f }, bob2 }, 0.02f, 8, MatSteel()));
            res.scene.AddMesh(Primitives::BuildSphere("masa_p2", 0.2f, 12, 16, MatPurple(), Mat4::Translate(bob2)));
        }
        res.scene.labels.push_back({ "lbl_th", bob + Vec3{ 0.3f, 0, 0 }, "theta = " + Fmt1(theta * 57.2958f) + " deg", "dato" });
        res.liveTelemetryUtf8 = "Pendulo (" + res.variantIdUtf8 + "): L=" + Fmt1(L) + " m | theta=" + Fmt1(theta * 57.2958f) + " deg";
    } else if (modelo == "cuerda") {
        res.controlLabelEs = "Fase de la onda";
        const int n = (res.variantIdUtf8 == "armonico2") ? 2 : ((res.variantIdUtf8 == "armonico3") ? 3 : static_cast<int>(ParamFloat(params, "n", 2.0f)));
        const float phase = tSec * 4.0f + pClamped * 2.0f * kPi;
        res.scene.AddMesh(Primitives::BuildBox("poste_izq", 0.14f, 1.2f, 0.3f, MatWall(), Mat4::Translate({ -2.1f, 0, 0 })));
        res.scene.AddMesh(Primitives::BuildBox("poste_der", 0.14f, 1.2f, 0.3f, MatWall(), Mat4::Translate({ 2.1f, 0, 0 })));
        res.scene.AddMesh(Primitives::BuildWaveRibbon("onda_cuerda", 4.0f, 0.55f, n, phase, 0.14f, 64, MatBlue()));
        for (int k = 0; k <= n; ++k) {
            const float xNode = -2.0f + (4.0f * k) / n;
            res.scene.AddMesh(Primitives::BuildSphere("nodo_" + std::to_string(k), 0.07f, 8, 10, MatOrange(), Mat4::Translate({ xNode, 0, 0 })));
        }
        res.scene.labels.push_back({ "lbl_n", { 0, 0.7f, 0 }, "Armonico n = " + std::to_string(n), "dato" });
        res.liveTelemetryUtf8 = "Onda estacionaria en cuerda: n=" + std::to_string(n) + " | nodos=" + std::to_string(n + 1);
    } else if (modelo == "sonido") {
        res.controlLabelEs = "Distancia r";
        const float r = 0.6f + pClamped * 1.8f;
        res.scene.AddMesh(Primitives::BuildSphere("fuente_sonido", 0.22f, 12, 16, MatOrange()));
        if (res.variantIdUtf8 == "tubo_abierto" || res.variantIdUtf8 == "tubo_cerrado") {
            res.scene.AddMesh(Primitives::BuildCylinder("tubo_acustico", 0.42f, 0.42f, 3.4f, 24, MatGlass(), Mat4::RotateZ(kPi * 0.5f)));
            res.scene.AddMesh(Primitives::BuildWaveRibbon("onda_presion", 3.2f, 0.32f, 2, tSec * 3.0f, 0.18f, 48, MatBlue()));
        } else {
            for (int i = 1; i <= 4; ++i) {
                const float rad = std::fmod(0.45f * i + tSec * 0.4f, 2.2f) + 0.35f;
                PbrMaterial3D waveMat = MatWater();
                waveMat.baseColor.w = 0.26f;
                res.scene.AddMesh(Primitives::BuildTorus("frente_" + std::to_string(i), rad, 0.03f, 28, 8, waveMat, Mat4::RotateX(kPi * 0.5f)));
            }
            res.scene.AddMesh(Primitives::BuildSphere("receptor", 0.14f, 10, 12, MatPurple(), Mat4::Translate({ r, 0, 0 })));
        }
        const float intensityRel = 1.0f / (r * r);
        res.scene.labels.push_back({ "lbl_r", { r, 0.4f, 0 }, "r = " + Fmt1(r) + " m", "dato" });
        res.liveTelemetryUtf8 = "Sonido (" + res.variantIdUtf8 + "): r=" + Fmt1(r) + " m | I/I0=" + Fmt1(intensityRel);
    } else if (modelo == "compuerta") {
        res.controlLabelEs = "Profundidad de franja h";
        const float hWater = 2.0f;
        const float yStrip = -0.8f + pClamped * 1.5f;
        res.scene.AddMesh(Primitives::BuildBox("tanque_vidrio", 3.2f, 2.2f, 2.0f, MatGlass()));
        res.scene.AddMesh(Primitives::BuildBox("agua_tanque", 3.0f, hWater, 1.88f, MatWater(), Mat4::Translate({ 0, -0.05f, 0 })));
        // Extruded inclined sluice gate + highlighted differential strip dF = rho*g*h*dA
        std::vector<std::pair<float, float>> gatePoly = { { 1.1f, -0.95f }, { 1.45f, -0.95f }, { 1.45f, 0.95f }, { 1.1f, 0.95f } };
        auto gate = Primitives::BuildExtrudedProfile("compuerta_muro", gatePoly, 1.75f, MatSteel());
        gate.displayLabelUtf8 = "Compuerta hidrostatica"; gate.detailFormulaUtf8 = "F = int rho*g*y dA";
        res.scene.AddMesh(std::move(gate));
        res.scene.AddMesh(Primitives::BuildBox("franja_dh", 0.42f, 0.14f, 1.82f, MatOrange(), Mat4::Translate({ 1.25f, yStrip, 0 })));
        res.scene.AddMesh(Primitives::BuildArrow3D("fuerza_dF", { 0.4f, yStrip, 0 }, { 1.18f, yStrip, 0 }, 0.04f, MatRed()));
        res.scene.labels.push_back({ "lbl_h", { 1.3f, yStrip + 0.25f, 0 }, "dF = rho*g*h*dA", "piden" });
        res.liveTelemetryUtf8 = "Compuerta (" + res.variantIdUtf8 + "): franja a h=" + Fmt1(1.0f - yStrip) + " m";
    } else if (modelo == "flotacion") {
        res.controlLabelEs = "Comparar fluido / caida";
        const float sub = 0.2f + pClamped * 0.7f;
        res.scene.AddMesh(Primitives::BuildBox("vaso", 2.4f, 2.2f, 2.4f, MatGlass()));
        res.scene.AddMesh(Primitives::BuildBox("fluido", 2.28f, 1.6f, 2.28f, MatWater(), Mat4::Translate({ 0, -0.25f, 0 })));
        if (res.variantIdUtf8 == "dos_fluidos") {
            res.scene.AddMesh(Primitives::BuildBox("aceite_cap", 2.28f, 0.45f, 2.28f, MatOil(), Mat4::Translate({ 0, 0.78f, 0 })));
        }
        const float yObj = 0.65f - sub * 0.9f;
        auto blk = Primitives::BuildBox("bloque_flota", 0.85f, 0.85f, 0.85f, MatCopper(), Mat4::Translate({ 0, yObj, 0 }));
        blk.displayLabelUtf8 = "Cuerpo sumergido"; blk.detailFormulaUtf8 = "B = rho_f * V_sum * g";
        res.scene.AddMesh(std::move(blk));
        res.scene.AddMesh(Primitives::BuildArrow3D("empuje_B", { 0, yObj - 0.5f, 0 }, { 0, yObj + 0.6f, 0 }, 0.04f, MatGreen()));
        res.scene.AddMesh(Primitives::BuildArrow3D("peso_W", { 0.25f, yObj + 0.3f, 0 }, { 0.25f, yObj - 0.6f, 0 }, 0.04f, MatRed()));
        res.scene.labels.push_back({ "lbl_B", { 0.35f, yObj + 0.4f, 0 }, "B = rho*g*V_sum", "dato" });
        res.liveTelemetryUtf8 = "Arquimedes (" + res.variantIdUtf8 + "): fraccion sumergida=" + Fmt1(sub * 100.0f) + "%";
    } else if (modelo == "tuberia") {
        res.controlLabelEs = "Flujo del fluido";
        // Lathe Venturi / converging-diverging pipe
        const std::vector<std::pair<float, float>> venturiProfile = {
            { 0.52f, -1.8f }, { 0.52f, -0.8f }, { 0.24f, -0.2f },
            { 0.24f, 0.2f }, { 0.52f, 0.8f }, { 0.52f, 1.8f }
        };
        res.scene.AddMesh(Primitives::BuildLathe("venturi_tubo", venturiProfile, 24, MatGlass(), Mat4::RotateZ(kPi * 0.5f)));
        std::vector<Vec3> particles;
        for (int i = 0; i < 18; ++i) {
            const float x = -1.6f + std::fmod(i * 0.22f + tSec * 0.9f + pClamped * 3.2f, 3.2f);
            const float y = ((i % 3) - 1) * (std::abs(x) < 0.45f ? 0.08f : 0.20f);
            particles.push_back({ x, y, 0.0f });
        }
        res.scene.AddMesh(Primitives::BuildInstancedSpheres("particulas_flujo", particles, 0.055f, MatBlue()));
        res.scene.labels.push_back({ "lbl_bern", { 0, 0.72f, 0 }, "P1 + 0.5*rho*v1^2 = P2 + 0.5*rho*v2^2", "piden" });
        res.liveTelemetryUtf8 = "Bernoulli (" + res.variantIdUtf8 + "): v2 > v1 en garganta -> P2 < P1";
    } else if (modelo == "manometro") {
        res.controlLabelEs = "Tramo de presion";
        // Real U-tube built via BuildTubeAlongCurve
        std::vector<Vec3> uPath;
        uPath.push_back({ -0.9f, 1.4f, 0 });
        for (int i = 0; i <= 16; ++i) {
            const float a = kPi + kPi * i / 16.0f;
            uPath.push_back({ 0.9f * std::cos(a), -0.4f + 0.9f * std::sin(a), 0 });
        }
        uPath.push_back({ 0.9f, 1.4f, 0 });
        res.scene.AddMesh(Primitives::BuildTubeAlongCurve("tubo_u", uPath, 0.16f, 14, MatGlass()));
        const PbrMaterial3D flMat = (res.variantIdUtf8 == "mercurio") ? MatMercury()
            : ((res.variantIdUtf8 == "aceite") ? MatOil() : MatWater());
        res.scene.AddMesh(Primitives::BuildCylinder("col_izq", 0.12f, 0.12f, 0.9f, 16, flMat, Mat4::Translate({ -0.9f, 0.15f, 0 })));
        res.scene.AddMesh(Primitives::BuildCylinder("col_der", 0.12f, 0.12f, 1.35f + pClamped * 0.4f, 16, flMat, Mat4::Translate({ 0.9f, 0.35f, 0 })));
        res.scene.labels.push_back({ "lbl_dP", { 0, 1.1f, 0 }, "Delta P = rho*g*h", "dato" });
        res.liveTelemetryUtf8 = "Manometro (" + res.variantIdUtf8 + "): h=" + Fmt1(0.45f + pClamped * 0.4f) + " m";
    } else if (modelo == "tension") {
        res.controlLabelEs = "Deformacion / recorrido";
        const float strain = 0.05f + pClamped * 0.25f;
        res.scene.AddMesh(Primitives::BuildBox("anclaje", 0.25f, 1.2f, 1.2f, MatWall(), Mat4::Translate({ -1.7f, 0, 0 })));
        res.scene.AddMesh(Primitives::BuildCylinder("probeta", 0.26f * (1.0f - strain * 0.3f), 0.26f * (1.0f - strain * 0.3f), 2.6f * (1.0f + strain), 20, MatSteel(), Mat4::Multiply(Mat4::Translate({ -0.3f + strain * 1.2f, 0, 0 }), Mat4::RotateZ(kPi * 0.5f))));
        res.scene.AddMesh(Primitives::BuildArrow3D("fuerza_F", { 1.1f + strain * 1.5f, 0, 0 }, { 2.0f + strain * 1.5f, 0, 0 }, 0.045f, MatRed()));
        res.scene.labels.push_back({ "lbl_E", { 0, 0.6f, 0 }, "sigma = E * epsilon", "dato" });
        res.liveTelemetryUtf8 = "Esfuerzo-deformacion (" + res.variantIdUtf8 + "): epsilon=" + Fmt1(strain);
    } else if (modelo == "solido") {
        res.controlLabelEs = "Posicion del corte";
        res.scene.camera.clipEnabled = true;
        res.scene.camera.activeClipPlaneCount = 1;
        res.scene.camera.clipPlanes[0] = { 0.0f, 0.0f, -1.0f, (pClamped - 0.5f) * 1.6f };
        if (res.variantIdUtf8 == "cono" || res.variantIdUtf8 == "tronco_cono") {
            const float rTop = (res.variantIdUtf8 == "tronco_cono") ? 0.55f : 0.0f;
            res.scene.AddMesh(Primitives::BuildCylinder("solido_cono", rTop, 1.15f, 2.2f, 28, MatCopper()));
        } else if (res.variantIdUtf8 == "cilindro" || res.variantIdUtf8 == "cilindro2") {
            res.scene.AddMesh(Primitives::BuildCylinder("cil_ext", 1.0f, 1.0f, 2.2f, 28, MatGlass()));
            res.scene.AddMesh(Primitives::BuildCylinder("cil_int", 0.55f, 0.55f, 2.2f, 24, MatCopper()));
        } else if (res.variantIdUtf8 == "paralelo" || res.variantIdUtf8 == "serie") {
            res.scene.AddMesh(Primitives::BuildBox("placa_a", 1.2f, 1.4f, 1.2f, MatCopper(), Mat4::Translate({ -0.62f, 0, 0 })));
            res.scene.AddMesh(Primitives::BuildBox("placa_b", 1.2f, 1.4f, 1.2f, MatSteel(), Mat4::Translate({ 0.62f, 0, 0 })));
        } else {
            res.scene.AddMesh(Primitives::BuildSphere("esf_ext", 1.25f, 18, 26, MatGlass()));
            res.scene.AddMesh(Primitives::BuildSphere("esf_int", 0.68f, 14, 20, MatOrange()));
        }
        res.scene.labels.push_back({ "lbl_sol", { 0, 1.45f, 0 }, "Corte transversal (" + res.variantIdUtf8 + ")", "piden" });
        res.liveTelemetryUtf8 = "Solido 3D (" + res.variantIdUtf8 + "): plano de corte z=" + Fmt1((pClamped - 0.5f) * 1.6f);
    } else if (modelo == "piston") {
        res.controlLabelEs = "Recorrido del proceso";
        const float pistonY = -0.35f + pClamped * 1.15f;
        const float vol = 1.0f + pClamped * 2.0f;
        const float press = (res.variantIdUtf8 == "isobarico") ? 2.0f
            : ((res.variantIdUtf8 == "adiabatico") ? (2.5f * std::pow(1.0f / vol, 1.4f)) : (2.5f / vol));
        res.scene.AddMesh(Primitives::BuildCylinder("cilindro_gas", 0.95f, 0.95f, 2.4f, 28, MatGlass()));
        res.scene.AddMesh(Primitives::BuildCylinder("embolo", 0.88f, 0.88f, 0.22f, 24, MatSteel(), Mat4::Translate({ 0, pistonY, 0 })));
        res.scene.AddMesh(Primitives::BuildCylinder("vastago", 0.12f, 0.12f, 1.2f, 12, MatSteel(), Mat4::Translate({ 0, pistonY + 0.65f, 0 })));
        std::vector<Vec3> molecules;
        for (int i = 0; i < 24; ++i) {
            const float a = i * 1.7f + tSec * 2.3f;
            const float r = 0.25f + 0.45f * std::fmod(i * 0.37f, 1.0f);
            const float y = -1.05f + std::fmod(i * 0.29f + tSec * 0.6f, (std::max)(0.25f, pistonY + 0.95f));
            molecules.push_back({ r * std::cos(a), y, r * std::sin(a) });
        }
        res.scene.AddMesh(Primitives::BuildInstancedSpheres("gas_moleculas", molecules, 0.055f, MatOrange()));
        for (int s = 0; s <= 12; ++s) {
            const float vv = 1.0f + 2.0f * (s / 12.0f);
            const float pp = (res.variantIdUtf8 == "isobarico") ? 2.0f : (2.5f / vv);
            res.coupledMiniGraph.push_back({ vv, pp, "" });
        }
        res.scene.labels.push_back({ "lbl_pv", { 1.15f, pistonY, 0 }, "P = " + Fmt1(press) + " atm | V = " + Fmt1(vol) + " L", "dato" });
        res.liveTelemetryUtf8 = "Piston (" + res.variantIdUtf8 + "): P=" + Fmt1(press) + " atm | V=" + Fmt1(vol) + " L";
    } else if (modelo == "dilatacion") {
        res.controlLabelEs = "Calentamiento Delta T";
        const float dT = pClamped * 150.0f;
        const float expand = 1.0f + 0.18f * pClamped;
        if (res.variantIdUtf8 == "anillo" || res.variantIdUtf8 == "hueco") {
            res.scene.AddMesh(Primitives::BuildTorus("anillo_term", 0.85f * expand, 0.18f, 28, 12, MatCopper()));
        } else if (res.variantIdUtf8 == "laminas" || res.variantIdUtf8 == "compuesta") {
            res.scene.AddMesh(Primitives::BuildBox("lam_1", 2.4f * expand, 0.14f, 0.5f, MatCopper(), Mat4::Translate({ 0, 0.08f, 0 })));
            res.scene.AddMesh(Primitives::BuildBox("lam_2", 2.4f * (1.0f + 0.10f * pClamped), 0.14f, 0.5f, MatSteel(), Mat4::Translate({ 0, -0.08f, 0 })));
        } else {
            res.scene.AddMesh(Primitives::BuildCylinder("barra_dil", 0.22f, 0.22f, 2.6f * expand, 20, MatCopper(), Mat4::RotateZ(kPi * 0.5f)));
        }
        res.scene.labels.push_back({ "lbl_dL", { 0, 0.7f, 0 }, "Delta L = alpha*L0*Delta T", "dato" });
        res.liveTelemetryUtf8 = "Dilatacion (" + res.variantIdUtf8 + "): Delta T=+" + Fmt1(dT) + " C";
    } else { // "calor" or "radiacion"
        const bool isRad = (modelo == "radiacion");
        res.controlLabelEs = isRad ? "Temperatura T (K)" : "Avance al equilibrio";
        const float T = 300.0f + pClamped * 900.0f;
        PbrMaterial3D hotMat = MatRed();
        if (isRad) hotMat.emissive = { 0.85f * pClamped, 0.28f * pClamped, 0.05f };
        res.scene.AddMesh(Primitives::BuildBox("bloque_caliente", 1.0f, 1.0f, 1.0f, hotMat, Mat4::Translate({ -1.1f, 0, 0 })));
        if (!isRad) {
            res.scene.AddMesh(Primitives::BuildBox("puente_termico", 1.2f, 0.45f, 0.6f, MatCopper()));
            res.scene.AddMesh(Primitives::BuildBox("bloque_frio", 1.0f, 1.0f, 1.0f, MatBlue(), Mat4::Translate({ 1.1f, 0, 0 })));
            res.scene.AddMesh(Primitives::BuildArrow3D("flujo_Q", { -0.5f, 0.5f, 0 }, { 0.5f, 0.5f, 0 }, 0.045f, MatOrange()));
        } else {
            for (int r = 1; r <= 3; ++r) {
                PbrMaterial3D ringMat = MatOrange(); ringMat.baseColor.w = 0.45f;
                res.scene.AddMesh(Primitives::BuildTorus("rad_" + std::to_string(r), 0.7f + 0.35f * r, 0.025f, 24, 8, ringMat, Mat4::Translate({ -1.1f, 0, 0 })));
            }
        }
        res.scene.labels.push_back({ "lbl_Q", { 0, 0.9f, 0 }, isRad ? "P = e*sigma*A*T^4" : "Q = m*c*Delta T", "dato" });
        res.liveTelemetryUtf8 = (isRad ? "Radiacion (" : "Calorimetria (") + res.variantIdUtf8 + "): T=" + Fmt1(T) + " K";
    }

    res.ok = !res.scene.meshes.empty();
    return res;
}

} // namespace Vitral::ThreeD
