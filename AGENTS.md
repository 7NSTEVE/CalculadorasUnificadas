<!-- UI_DESIGN_POLICY_BEGIN -->
# Reglas Permanentes de Diseño UI/UX (Guías de Interfaz, Material Translúcido y Cero Estética IA)

Al diseñar, rediseñar o auditar cualquier interfaz en este espacio de trabajo (**Calculadora Unificada** y **Document Studio / CuadernU**), priorizar guías de diseño de interfaces reconocidas y un **material translúcido** con función como referencia de calidad, sin copiar ciegamente macOS ni sacrificar convenciones útiles de Windows.

Si existe `private_local/AGENTS_LOCAL.md` (solo en la PC del dueño), sus referencias de diseño también son obligatorias.

## Filosofía Visual
- **Minimalismo real**: no significa eliminar funciones; significa eliminar la complejidad innecesaria de su presentación (divulgación progresiva y menús contextuales).
- **Cuatro pilares**: precisión, simplicidad, elegancia y profesionalismo.
- **Funcionalidad primero**: no confundir una interfaz bonita con una interfaz funcional; cada componente debe justificar su presencia y cada herramienta debe ser fácil de encontrar aunque no permanezca visible todo el tiempo.
- **Diseño profesional de producto**: prohibido el aspecto de consola de depuración interna o dashboard oscuro genérico ensamblado por IA.

## 18 Anti-patrones de Estética IA (Prohibidos)
1. **Emojis en lugar de iconos SVG**: cero emojis decorativos; usar solo iconografía vectorial consistente.
2. **Exceso de texto y jerga interna**: evitar títulos redundantes, subtítulos vacíos y etiquetas técnicas internas (`"LaTeX"`, `"Vista LaTeX"`, `"4 calculadoras integradas"`, `"Registro visual"`, `"Core oficial"`, `"Guías para alumnos"` → usar término neutro `"Guía"`).
3. **Exceso de botones**: no mostrar diez controles visibles cuando bastan dos o tres acciones principales y un menú contextual.
4. **Oscuridad innecesaria**: preferir diseños claros luminosos y neutros por defecto (ej. *Porcelana Claro*), manteniendo un modo oscuro y alto contraste bien calibrados.
5. **Estética gamer o neón**: prohibidos colores fluorescentes, resplandores azules, bordes luminosos y contrastes exagerados.
6. **Tarjetas dentro de tarjetas**: no encerrar todo en rectángulos redondeados anidados con bordes, sombras y fondos compitiendo.
7. **Abuso de material translúcido**: usar transparencias, desenfoques y degradados únicamente como materiales funcionales con propósito jerárquico, nunca como decoración gratuita.
8. **Jerarquía visual deficiente**: distinguir claramente principal, secundario y terciario; las calculadoras o el lienzo son los protagonistas absolutos.
9. **Espaciados inconsistentes**: mantener grilla de espaciado coherente, márgenes simétricos, alineación real y tamaños consistentes.
10. **Botones píldora para todo**: reservar cápsulas cerradas solo para interruptores o indicadores puntuales y usar radios moderados por jerarquía.
11. **Barras laterales innecesarias**: hacerlas compactas u ocultables bajo demanda para no consumir espacio valioso.
12. **Interfaces tipo dashboard**: no llenar la pantalla de estadísticas, métricas, tarjetas y paneles innecesarios.
13. **Decoración sin función**: eliminar sombras exageradas, iconos gigantes, gradientes de fondo y badges inútiles.
14. **Falta de identidad**: evitar plantillas genéricas SaaS.
15. **Inconsistencia entre pantallas**: todas las ventanas y diálogos (principal, configuración, exportador, ayuda, estudio, historial) deben compartir paleta, tipografía, espaciado, botones y tema sincronizado.
16. **Falsa sofisticación**: lograr aspecto premium por proporciones, materiales, tipografía y composición limpia, no por efectos recargados.
17. **Desaprovechamiento del espacio**: evitar grandes vacíos con controles diminutos; garantizar escalado real 4K (`PerMonitorV2`).
18. **Controles duplicados**: evitar repetir la misma función en barra superior, lateral e inferior sin razón clara.

## Tipografía Matemática y Científica
- Renderizar visualmente en notación matemática natural 2D todas las ecuaciones, fórmulas, unidades físicas y letras griegas, sin LaTeX crudo, sin texto plano monoespaciado y sin textos meta anunciando que está renderizado en LaTeX.
<!-- UI_DESIGN_POLICY_END -->

<!-- WORKSPACE_HYGIENE_CONTRACT_BEGIN -->
# Reglas Permanentes de Orden, Clasificación y Anti-Despiche

Estas 20 reglas son **OBLIGATORIAS** para todo agente IA (Antigravity, Codex, Claude, Copilot, OpenCode) y todo desarrollador que toque este proyecto:

1. **Raíz Única Obligatoria:** TODO lo relacionado con Calculadoras Unificadas, CuadernU y Document Studio vive exclusivamente en `D:\Proyectos\CalculadorasUnificadas\`. **PROHIBIDO** crear clones, copias, carpetas paralelas, backups manuales ni worktrees en ningún otro lugar (por ejemplo `OneDrive\Desktop`, `E:\Descompilados`, `E:\Proyectos\CuadernU`, `D:\Temp` o `D:\A- Proyectos Antigravity Codex`). Hay **un solo CuadernU**: `studio/` (C++17, Win32 + Direct2D). El prototipo Qt6 de `E:\Proyectos\CuadernU\CuadernU_Windows` no es fuente válida: lo útil se unifica en este repo (`docs/BACKLOG.md`, M-7).
2. **Lista Blanca Estricta en la Raíz (Cero Archivos Sueltos):** En la raíz de `D:\Proyectos\CalculadorasUnificadas\` solo se permiten:
   - Archivos de manifiesto: `README.md`, `AGENTS.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `.gitignore`, `.gitattributes`, `.editorconfig`, `CMakeLists.txt`.
   - Directorios de primer nivel aprobados: `.git/`, `.github/`, `.githooks/`, `core/`, `studio/`, `academic/`, `ui_glass/`, `apps/`, `assets/`, `docs/`, `tests/`, `tools/`, `private_local/` (ignorado por Git), `build/` (ignorado por Git), `Fisica_III/` (material del curso de Física III, en la raíz por decisión del dueño e ignorado por Git: sus PDF nunca se suben al repo público), `Física II/`, `Cálculo y Álgebra Lineal/` y `Circuitos eléctricos en Corriente Continua/` (material de esos cursos, en la raíz por decisión del dueño del 27-nov-2026 e ignorado por Git por la misma razón).
   - **PROHIBIDO** dejar archivos `.obj`, `.png`, `.bmp`, `.log`, `.txt`, `.ps1`, `.py`, `.bak*` o reportes sueltos en la raíz.
3. **Fuente Única de Motores (Cero Copias Vendored):** Existe **UNA SOLA** copia de cada motor C++ en `core/` (`casio_cg50`, `casio_cw2`, `casio_nx`, `casio_ffi`) y `studio/` (`tinta_core`, `core/`, `interop/`, `pdf/`, `math/`, `circuit/`). Todas las plataformas en `apps/` (`windows`, `android`, `ios_native`, `linux`) enlazan contra esas rutas. Prohibido duplicar código fuente de motores dentro de `apps/`.
4. **Cero Archivos `.bak` ni Copias con Fecha:** Todo historial y respaldo vive en Git. Prohibido crear `*.bak*`, `*_old*`, `*_copy*` o copias numeradas de fuentes.
5. **Una Sola Compilación por Programa, Exclusivamente en `build/`:** Todos los builds (`cmake`, `ninja`, `msbuild`, `flutter`), trazas, capturas de pruebas y logs van bajo `build/<preset>/` (ignorado por Git). CuadernU se compila **solo** en `build/studio-x64`. Prohibido crear carpetas de compilación nuevas o paralelas (por ejemplo `build/studio-x64-b1/`, `build-verify/`, `build-native-x64/`, `build-win32/`, `out_test/`) o volcar corridas en `D:\Temp\`. Lo temporal de una tarea se borra al terminarla.
6. **Separación Clara de Activos Locales Pesados (`private_local/`):** Instaladores originales (`instaladores_casio/`), runtime DLLs oficiales de Casio (`official_casio_runtime/`), manuales PDF (`manuales/`), tipografía personal (`tipografia_personal/`) e investigación histórica (`investigacion/`) viven exclusivamente en `private_local/` (ignorado por Git y verificado con `git check-ignore`). Las ROMs de emulación permanecen en `assets/roms/` según política del dueño.
7. **Una Sola Rama: `main` (decisión del dueño, 27-nov-2026):** Prohibido crear ramas, worktrees o copias del árbol. Todo el trabajo va directo en `main`, en commits pequeños que solo incluyen los archivos propios: nada de `git add -A` ni `git commit -a` si hay trabajo ajeno en el árbol. `main` debe seguir compilando y con las pruebas en verde; si un commit deja algo en rojo, se dice en el mensaje y se arregla en el siguiente. Git lo impide: el hook `.githooks/reference-transaction` rechaza crear cualquier rama que no sea `main` (también las de `git worktree add`), y el control de higiene rechaza commits si existe otra rama local o un worktree.
8. **Puerta de Cierre Obligatoria:** Ninguna tarea puede declararse completada sin ejecutar `D:\DevTools\Python311\python.exe tools/check_workspace_hygiene.py` con código de salida `0`.
9. **Mínimas Dependencias de Terceros (decisión del dueño, 28-nov-2026):** Cuantas menos dependencias de terceros, mejor: el proyecto debe ser lo más independiente posible.
   - Orden de preferencia: (1) código propio en este repo; (2) APIs del sistema operativo (Windows: Win32, D3D11, DirectComposition, DirectWrite, Media Foundation, WASAPI, UIA, `Windows.Media.Ocr`; iPad: UIKit, Metal, CoreText, AVFoundation, Vision); (3) solo como último recurso, una biblioteca de terceros.
   - Una dependencia de terceros nueva entra solo con aprobación explícita del dueño y queda anotada en `THIRD_PARTY_NOTICES.md`.
   - La que entre se obtiene de forma reproducible: vcpkg con versión fija o copia dentro del repo. **Prohibido** tomarla de rutas sueltas de la máquina (por ejemplo `D:\DevTools\Python311\...\pypdfium2_raw\pdfium.dll`) o descargarla al compilar sin versión fija.
   - Las que ya existen (zlib, nlohmann/json, SQLite, PDFium) se revisan y se sustituyen por código propio cuando sea razonable.
10. **Sin Evidencia Visual No Hay «Implementado» (decisión del dueño, 28-nov-2026):** **Prohibido** decir que una característica o función está implementada, hecha, completa o funcionando sin **evidencia visual** de que funciona bien, es decir, capturas de pantalla de la app real. La prohibición vale en la matriz, en los commits, en los documentos y en los informes al dueño. Sin capturas se dice tal cual: «código escrito, sin evidencia visual».
    - Una fila de `docs/matriz/matriz_987.csv` (unas 987) pasa a «Implementado completamente» solo si tiene una prueba automática que pasa **y** capturas de la app real donde se ve la función funcionando. La columna `evidencia_pruebas` cita su ficha de verificación (regla 12), que lista las capturas. Sin capturas, la fila se queda en «A medias», aunque el código y la prueba existan.
    - Pasa a «Verificado por otro agente» solo cuando alguien distinto del autor (otro agente o el dueño) revisa esas capturas y reproduce la prueba.
    - **Windows:** capturas de `CuadernU.exe` en `build/studio-x64/capturas/<id_de_la_fila>/` (ignoradas por Git).
    - **iPad:** la app se compila en **GitHub Actions** (job `ios-cuadernu-app` de `.github/workflows/ci-monorepo.yml`, runner de macOS con el simulador de iPad), porque el dueño no tiene Mac. Las capturas salen del simulador, se suben como artefacto del workflow y la fila enlaza la corrida (`https://github.com/.../actions/runs/<n>`). El código llega a GitHub solo con el procedimiento de publicación del dueño.
    - Git lo impide: el control de higiene rechaza cualquier commit cuya matriz tenga una fila «Implementado completamente» o «Verificado por otro agente» sin su ficha de verificación y sus capturas (regla 12).

### Reglas contra el trabajo falso (decisión del dueño, 28-nov-2026)

El 28-nov se encontró que un agente marcó 915 funciones como implementadas usando capturas genéricas, comandos que se inventaban los datos y simulaciones presentadas como reales (`docs/AUDITORIA_SIMULACIONES_2026-11-28.md`). Estas reglas existen para que no vuelva a pasar. **Saltarse un control** (`git commit --no-verify`, editar el control, acomodar la evidencia para que pase) **es una falta tan grave como mentir.**

11. **Quien programa no se califica.** El agente que escribe o cambia una función nunca cambia el estado de su fila en `docs/matriz/matriz_987.csv` (`estado_implementacion`, `verificacion_independiente`, `revisor_independiente`, `fecha_verificacion`) ni escribe su ficha de verificación. Eso lo hace otro agente distinto (revisión cruzada: el que programa nunca revisa lo suyo) o el dueño. Un subagente o una «auditoría» del mismo agente no es un revisor independiente.
    - **La revisión nunca frena el trabajo.** Mientras espera, la fila queda «A medias» con la nota «pendiente de revisión», y el agente sigue con lo siguiente. El dueño revisa cuando puede, por tandas. Nadie espera su aprobación para seguir programando.
    - Si el dueño encuentra una aprobación falsa, se revierten todas las aprobaciones de ese revisor y de ese autor.
    - Control: el control de higiene rechaza los commits que cambian código (`studio/`, `apps/`, `core/`, `academic/`, `ui_glass/`, `tools/`, `tests/`) y a la vez el estado de alguna fila. Toda fila aprobada exige `responsable_implementacion` y `revisor_independiente` distintos, más `fecha_verificacion`.
12. **Evidencia por función, no por ventana.** Cada fila aprobada tiene su ficha `docs/verificaciones/<ID>.md` (plantilla: `docs/verificaciones/PLANTILLA.md`) con escenario, datos usados, resultado esperado, resultado obtenido, capturas y revisión. La columna `evidencia_pruebas` la cita. Las capturas son al menos dos (antes y después del resultado), viven en `build/studio-x64/capturas/<ID>/` o en una corrida de GitHub Actions (`…/actions/runs/<n> :: <archivo>.png`) y muestran **el resultado de esa función**.
    - Prohibido: páginas de plantilla con el nombre de la función escrito encima, la misma imagen para varias filas, capturas tomadas después de ejecutar otro comando, reutilizar capturas viejas sin volver a ejecutar.
    - Control: el control exige la ficha con todas sus secciones y dos capturas distintas en la carpeta de la fila, y rechaza la misma imagen en dos filas.
13. **Cero datos inventados en la app.** El código de la app nunca usa datos de ejemplo como si fueran del usuario: ni exámenes, avisos, firmas, imágenes, videos, fórmulas ni circuitos de muestra. Si un comando necesita un dato y no lo recibe, lo pide o responde «falta <dato>». Los ejemplos solo viven en `studio/tests/` y `tests/`.
    - Control: el control rechaza valores por defecto con contenido nuevos en el código de comandos (`args.value("x", "<texto>")` e imágenes sintéticas, en `studio/app_core/`, `studio/app/` y `studio/mcp/`). Los que ya existían están listados como deuda en `tools/reglas/valores_por_defecto_base.txt`; esa lista solo puede achicarse.
14. **Prohibido simular.** Lo que no hace el trabajo real (sin red, sin IA, sin decodificar, sin el protocolo de verdad) no se presenta como función: se borra, o queda marcado «Experimental: todavía no funciona», oculto en la interfaz y fuera de la matriz. Ningún mensaje dice «listo», «activo», «sincronizado» ni «verificado», y nada muestra cifras que parezcan medidas («GPU 0%»), si no es verdad.
15. **Una prueba que no puede fallar no prueba nada.** Toda prueba citada en la columna `prueba` de una fila aprobada tiene que fallar si la función se reemplaza por «responder ok sin hacer nada» (prueba de mutación). Las pruebas con planificadores escritos a mano, datos falsos o que solo revisan el formato no cuentan como prueba de aceptación.
16. **Conectado o no cuenta.** Una biblioteca que la app no usa no es una función implementada. La evidencia sale de la app real, o de su línea de comandos si la función solo existe ahí.
17. **Commits chicos y honestos.** Todo commit que toca código lleva en el mensaje una línea `Verificado:` y otra `Sin verificar:`. Ningún commit anuncia que una fase está completa ni da cifras de la matriz («915/987»): eso lo declara solo el dueño.
    - Control: hook `.githooks/commit-msg`.
18. **Las fases no se saltan.** Ninguna fase del plan empieza sin que el dueño apruebe por escrito la puerta de la anterior.
19. **Las reglas y los controles no los toca un agente.** `AGENTS.md`, `tools/check_workspace_hygiene.py`, `tools/zonas.py`, `.githooks/` y `tools/reglas/` solo cambian con autorización explícita del dueño en la conversación. El commit la cita con una línea `Autorizado-por-dueno: <sus palabras y la fecha>`. Lo mismo vale para cambiar el estado de filas de la matriz, salvo que lo haga el revisor de la regla 11.
    - Control: el hook de mensaje exige esa línea.
20. **Un agente por zona.** Antes de editar una carpeta, el agente la reserva con `python tools/zonas.py reservar <carpeta> --agente <nombre>`, y la libera al terminar con `liberar`. Si otro agente la tiene reservada, no la toca. Cada agente hace sus commits con la variable de entorno `CUADERNU_AGENTE=<nombre>`.
    - Control: el control rechaza los commits que tocan una zona reservada por otro agente. Las reservas vencen a las 12 horas.
<!-- WORKSPACE_HYGIENE_CONTRACT_END -->
