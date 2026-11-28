# Lenguaje de Diseño de CuadernU (Vitral UI — Fase 5)

## 1. Principios rectores
CuadernU sigue los cuatro atributos rectores de producto: **precisión, simplicidad, elegancia y profesionalismo**, inspirados en las guías de diseño nativas y materiales translúcidos funcionales, respetando atajos, escalado `PerMonitorV2` y accesibilidad nativa de Windows y iPadOS.

- **Minimalismo real:** nunca se eliminan funciones; se ordenan por divulgación progresiva, barra contextual de 5–7 herramientas, inspector lateral desplegable y paleta `Ctrl+K`.
- **Lienzo protagonista:** el papel, la tinta y el contenido científico ocupan más del 88 % del área de ventana.
- **Cero estética IA:** cero emojis en controles, cero jerga interna técnica visible al usuario, cero tarjetas dentro de tarjetas, cero paneles decorativos, cero colores neón.
- **Cero fotogramas GPU en reposo:** el motor Vitral compone únicamente cuando hay entrada, animación activa o cambio de estado (`0.0 %` CPU y `0` fotogramas en reposo).

## 2. Paleta y temas sincronizados

| Token | Porcelana Claro (defecto) | Oscuro Calibrado | Alto Contraste (WCAG AAA ≥ 7:1) |
|---|---|---|---|
| `surface.canvas` | `#F7F7F5` | `#16171A` | `#000000` |
| `surface.paper` | `#FFFFFF` | `#1E2025` | `#0A0A0A` |
| `surface.chrome_glass` | `#FFFFFF` (opacidad 0.84) | `#22252C` (opacidad 0.84) | `#000000` (opacidad 1.0) |
| `text.primary` | `#1C1C1E` (16.4:1) | `#F2F2F7` (15.1:1) | `#FFFFFF` (21.0:1) |
| `text.secondary` | `#52555E` (7.1:1) | `#A6ABB6` (7.6:1) | `#FFE600` (17.1:1) |
| `accent.primary` | `#0B57D0` | `#5B9BFF` | `#00E5FF` |
| `border.hairline` | `#D8DCE3` | `#343842` | `#FFFFFF` |
| `semantic.data` | `#C85A00` | `#FF9F43` | `#FFB300` |
| `semantic.ask` | `#6D28D9` | `#B794F4` | `#E0B0FF` |

## 3. Grilla, tipografía y radios concéntricos
- **Grilla base:** `4 pt` (`4, 8, 12, 16, 20, 24, 32 pt`).
- **Radios concéntricos:** contenedor `12 pt`, padding `4 pt` → control interno `8 pt`; botones secundarios `8 pt`; cápsulas reservadas únicamente a interruptores y chips de estado.
- **Tipografía:** `Segoe UI Variable` (Windows) / `SF Pro` (iPad) para interfaz; notación matemática natural 2D vectorial (`DirectWrite` / `CoreText`) para fracciones, integrales, exponentes, matrices y letras griegas — nunca LaTeX crudo.
- **Iconografía vectorial:** 250 iconos monocromáticos SVG/path con trazo uniforme `1.5 pt` y tapas redondeadas.

## 4. Arquitectura de 6 superficies (mismo diseño en Windows y iPad)
1. **Biblioteca:** cuadrícula/lista de cuadernos, carpetas de color, jerarquía de 4 niveles, filtros de favoritos/recientes/papelera y bandeja bajo demanda **«Llegó nuevo»** (3.15).
2. **Editor:** lienzo/PDF protagonista, barra flotante de 5–7 herramientas, inspector contextual de selección (tinta, foto de pizarra, geometría de página, escena 3D), **pestaña discreta en el borde derecho para las 4 calculadoras Casio (`Alt+C`)**, visor nativo de YouTube acoplado o flotante y barra de grabación sincronizada.
3. **Buscar:** búsqueda global FTS5 instantánea (`< 150 ms`) en cuadernos cerrados, PDFs, escritura manuscrita, audio y subtítulos de YouTube.
4. **Estudiar:** tarjetas SM-2, cintas de estudio, tutor paso a paso con motor 3D nativo Vitral (14 familias) y vista bajo demanda **«Hoy»** con eventos importantes y alertas de choque.
5. **Compartir:** enlaces con permiso (`Ver`, `Comentar`, `Editar`) y caducidad, control de cifrado de extremo a extremo, presencia y comentarios anclados.
6. **Ajustes:** cuentas y nube, apariencia y accesibilidad, atajos, permisos de agentes IA, conectores académicos y respaldo.

## 5. Regla de paridad estructural UIA / Persona–Agente
Todo control interactivo construido sobre `Vitral::Ui::UiNode` **exige** un `boundCommandId` o `boundSettingKey` validado contra `CuadernU::Core::RegistroComandos` / `RegistroAjustes` y expone automáticamente un proveedor `IRawElementProviderSimple` / `IInvokeProvider` de Windows UI Automation.
