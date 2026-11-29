# Catálogo completo de paridad de CuadernU frente a OneNote, GoodNotes 6 y Notability

> **Archivo generado automáticamente** por `tools/catalogo_paridad.py generar` a partir de `docs/matriz/matriz_987.csv`, `docs/matriz/vinculos.csv`, `docs/paridad/capacidades.csv` y `docs/paridad/adiciones_matriz.csv`. No editar a mano.

## Resumen cuantitativo exacto

| Métrica | Valor exacto | Fuente |
|---|---:|---|
| Filas totales en `matriz_987.csv` | **987** (`0` implementadas con capturas, `809` a medias, `136` pendientes, `42` no aplica) | `docs/matriz/matriz_987.csv` |
| IDs de `matriz_987.csv` asignados a capacidades | **987 / 987** (`0` sin asignar, `0` duplicados) | `docs/paridad/capacidades.csv` |
| Filas revisadas en código en `vinculos.csv` | **119 / 987** (`0` reales con ficha, `81` conectadas sin capturas, `33` faltan, `1` simuladas, `1` motor sin conectar, `3` no aplica; `868` pendientes de revisión) | `docs/matriz/vinculos.csv` |
| Capacidades funcionales frente a ON / GN6 / NT (secciones 1–17) | **201** (`141` ya representadas en la matriz + `60` **NUEVAS**) | `docs/paridad/capacidades.csv` |
| Desglose por amplitud en rivales (secciones 1–17) | **91** en las 3 apps · **53** en 2 apps · **57** en 1 app | `docs/paridad/capacidades.csv` |
| Opciones y personalizaciones de Ajustes (sección 18, dominio `SET`) | **47** (`CU-SET-001` a `CU-SET-047`) | `docs/paridad/adiciones_matriz.csv` |
| Total de filas nuevas propuestas en `Pendiente` | **107** (`60` funcionales + `47` de configuración) | `docs/paridad/adiciones_matriz.csv` |
| Agrupaciones de otras apps y `No aplica` (sección 19) | **10** capacidades (`154` filas de `matriz_987.csv`) | `docs/paridad/capacidades.csv` |

> [!WARNING]
> Según las reglas 10 a 12 de `AGENTS.md`, «Conectado» en `vinculos.csv` significa que el código hace el trabajo y se alcanza desde la ventana, pero **carece todavía de capturas de verificación y de revisión independiente**, por lo que en `matriz_987.csv` permanece con `0` funciones aprobadas.

---

### Desglose por sección (amplitud en rivales y brechas nuevas)

| Sección | Total | En las 3 | En 2 | En 1 | En `matriz_987` | Filas **NUEVAS** |
|---|---:|---:|---:|---:|---:|---:|
| 1. Herramientas de escritura | **16** | 8 | 3 | 5 | 11 | 5 |
| 2. Borrar, seleccionar y transformar | **12** | 7 | 1 | 4 | 6 | 6 |
| 3. Formas, reglas y geometría | **7** | 3 | 1 | 3 | 3 | 4 |
| 4. Gestos, lápiz y tacto | **11** | 6 | 4 | 1 | 6 | 5 |
| 5. Reconocimiento y tinta inteligente | **10** | 3 | 1 | 6 | 8 | 2 |
| 6. Páginas, papel y lienzo | **19** | 9 | 6 | 4 | 13 | 6 |
| 7. Objetos y contenido en la página | **31** | 10 | 9 | 12 | 21 | 10 |
| 8. Organización y biblioteca | **15** | 8 | 3 | 4 | 12 | 3 |
| 9. Búsqueda | **3** | 2 | 1 | 0 | 3 | 0 |
| 10. PDF y documentos | **9** | 3 | 5 | 1 | 7 | 2 |
| 11. Matemáticas | **5** | 1 | 3 | 1 | 4 | 1 |
| 12. Audio, video y voz | **16** | 6 | 6 | 4 | 11 | 5 |
| 13. Estudio e IA | **11** | 3 | 5 | 3 | 9 | 2 |
| 14. Sincronización, respaldo y seguridad | **6** | 5 | 1 | 0 | 6 | 0 |
| 15. Compartir, colaborar y enseñar | **10** | 6 | 2 | 2 | 7 | 3 |
| 16. Importar y exportar | **10** | 3 | 1 | 6 | 8 | 2 |
| 17. Interfaz y plataforma | **10** | 8 | 1 | 1 | 6 | 4 |
| 18. Opciones y personalizaciones (dominio `SET`) | **47** | 23 | 16 | 8 | 0 | 47 |

---

## 1. Herramientas de escritura

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S01-01` | Pluma estilográfica sensible a presión e inclinación | Sí | Sí | Sí | Conectado (11/11) — Probar el criterio de aceptación con el lápiz real | `GN-INK-011`, `NT-INK-013` (+9 más; 11 filas) |
| `S01-02` | Nitidez de punta ajustable (0–100 %) en la pluma estilográfica | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-096`) |
| `S01-03` | Bolígrafo digital de trazo uniforme | Sí | Sí | Sí | Conectado (4/4) — Probar el criterio de aceptación con el lápiz real | `GN-INK-012`, `NF-INK-017` (+2 más; 4 filas) |
| `S01-04` | Pincel artístico y estilos adicionales de pluma | — | Sí | — | Conectado (1/1) — Probar el criterio de aceptación con el lápiz real | `NS-INK-022` |
| `S01-05` | Lápiz con textura de grafito y sombreado por inclinación | Sí | Sí | Sí | Falta (1/1) — Existe el estilo «Lápiz», pero no está comprobado que dibuje textura de grafito. | `NT-INK-014` |
| `S01-06` | Pluma de caligrafía de punta biselada | — | — | Sí | Falta (1/1) — Existe el estilo «Caligrafía», pero no está comprobado el trazo de punta biselada según el ángulo. | `NT-INK-015` |
| `S01-07` | Estilos de trazo discontinuo y punteado en plumas, resaltadores y figuras | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-INK-099`) |
| `S01-08` | Efectos especiales de tinta (arcoíris, galaxia y metálicos) | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-INK-110`) |
| `S01-09` | Resaltador translúcido, recto automático y detrás de la tinta | Sí | Sí | Sí | Conectado (7/7) — Comprobar que el PDF exportado conserve la transparencia del resaltado. | `GN-INK-015`, `NT-INK-016` (+5 más; 7 filas) |
| `S01-10` | Preajustes de grosor y variación dinámica de trazo | Sí | Sí | Sí | Conectado (6/6) — Probar con el lápiz real. | `GN-INK-013`, `NT-INK-025` (+4 más; 6 filas) |
| `S01-11` | Curva de presión y sensibilidad del lápiz ajustable | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-097`) |
| `S01-12` | Estabilización del trazo ajustable (0–100 %) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-098`) |
| `S01-13` | Paletas de color propias, cuentagotas y selector HEX/RGB | Sí | Sí | Sí | Conectado: 3 · Falta: 2 — Hay 5 colores fijos y un color personalizado | `GN-INK-014`, `NT-INK-023` (+3 más; 5 filas) |
| `S01-14` | Plumas favoritas guardadas (herramienta, color y grosor) | Sí | Sí | Sí | Falta (1/1) — No se pueden guardar plumas favoritas configuradas. | `FX-INK-015` |
| `S01-15` | Puntero láser (punto y trazo temporal que se desvanece) | Sí | Sí | Sí | Conectado (2/2) — Probar en modo presentador. | `NT-INK-022`, `FX-INK-020` |
| `S01-16` | Cinta opaca de memorización y enmascaramiento para estudio (12 tamaños, revelar/cubrir todo) | — | Sí | Sí | Conectado: 1 · Falta: 1 — Probar ocultar y mostrar la cinta con el lápiz. | `NT-INK-021`, `FX-INK-023` |

## 2. Borrar, seleccionar y transformar

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S02-01` | Borrador por trazo completo y por área/precisión con tamaños | Sí | Sí | Sí | Conectado (7/7) — Probar con el lápiz real. | `GN-INK-016`, `NT-INK-017` (+5 más; 7 filas) |
| `S02-02` | Borrador selectivo (borrar solo resaltador o solo tinta) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-099`) |
| `S02-03` | Volver automáticamente a la herramienta anterior tras borrar | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-100`) |
| `S02-04` | Deshacer y rehacer ilimitados en lienzo, capas y objetos | Sí | Sí | Sí | Conectado (2/2) — Arreglado el 28-nov: desde 54e1a94 la ventana no ejecutaba Deshacer ni Rehacer | `NF-INK-029`, `NF-INK-030` |
| `S02-05` | Lazo de selección libre y rectangular accesibles a la vez en la barra | Sí | Sí | Sí | Conectado (7/7) — Comprobar escalar y rotar con varios objetos y que la rotación se exporte a PDF. | `GN-INK-018`, `NT-INK-018` (+5 más; 7 filas) |
| `S02-06` | Filtro del lazo por tipo de objeto (tinta, imágenes, texto, figuras o comentarios) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-101`) |
| `S02-07` | Mover, escalar y rotar varios objetos seleccionados a la vez | Sí | Sí | Sí | Conectado: 1 · Falta: 3 — Escalar y rotar a la vez varios objetos seleccionados no está comprobado. | `GN-INK-019`, `MS-INK-024` (+2 más; 4 filas) |
| `S02-08` | Recolorear y cambiar el grosor de trazos seleccionados | Sí | Sí | Sí | Conectado (1/1) — Probar con el lápiz real. | `MS-INK-018` |
| `S02-09` | Cortar, copiar, duplicar, guardar como elemento y capturar la selección como imagen | Sí | Sí | Sí | Conectado (1/1) — Probar con el lápiz real. | `NT-INK-026` |
| `S02-10` | Insertar o cerrar espacio vertical y horizontal empujando el contenido | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-111`) |
| `S02-11` | Agrupar/desagrupar objetos y orden de apilamiento (traer al frente / enviar al fondo) | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-102`) |
| `S02-12` | Guías dinámicas de alineación, distribución uniforme e imán a la cuadrícula | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-103`) |

## 3. Formas, reglas y geometría

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S03-01` | Enderezar formas al mantener el trazo con pausa real | Sí | Sí | Sí | Conectado (6/6) — Probar con el lápiz real. | `GN-INK-025`, `MS-INK-023` (+4 más; 6 filas) |
| `S03-02` | Líneas, flechas y figuras geométricas con vértices editables | Sí | Sí | Sí | Conectado: 1; Sin revisar (4 a medias) — La flecha se dibuja arrastrando en la ventana | `NS-INK-033`, `GN-EDIT-028` (+3 más; 5 filas) |
| `S03-03` | Formas cerradas con relleno y color de relleno independiente | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-104`) |
| `S03-04` | Conectores inteligentes que siguen a las figuras al moverlas | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-105`) |
| `S03-05` | Ejes coordenados 2D (primer cuadrante y cuatro cuadrantes) acoplables a cuadrícula | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-112`) |
| `S03-06` | Regla graduada arrastrable y rotatoria con indicador de ángulo | Sí | Sí | Sí | Conectado (1/1) — La tinta se alinea a la regla, pero la regla no se puede arrastrar ni girar con el lápiz o el dedo. | `NT-INK-020` |
| `S03-07` | Transportador, escuadra y compás interactivos | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-INK-113`) |

## 4. Gestos, lápiz y tacto

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S04-01` | Rechazo de palma real y modo «solo el lápiz escribe» | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-106`) |
| `S04-02` | Pellizcar para zoom, paneo con dos dedos / herramienta Mano y escritura táctil opcional | Sí | Sí | Sí | Conectado: 1 · Falta: 1 — No hay pellizco ni paneo con dos dedos (sin WM_GESTURE ni gestos de puntero). | `ON-INK-026`, `AP-INK-016` |
| `S04-03` | Toque con 2 dedos para deshacer y con 3 dedos para rehacer | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-UI-107`) |
| `S04-04` | Gestos de tinta con el lápiz (tachar para borrar y rodear para seleccionar) | — | Sí | — | Conectado (3/3) — Probar con el lápiz real que no borre imágenes ni texto. | `GN-INK-017`, `FX-INK-025`, `AP-INK-026` |
| `S04-05` | Doble toque, presión lateral y botón del lápiz activo | Sí | Sí | Sí | Falta: 1; Sin revisar (1 a medias) — Comprobar que un evento real del lápiz lo active en Windows | `NF-INK-024`, `MS-UI-090` |
| `S04-06` | Cursor de vista previa con color y grosor al acercar el lápiz (hover) | Sí | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-INK-114`) |
| `S04-07` | Respuesta háptica al escribir y acoplar formas en lápices compatibles | Sí | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-INK-115`) |
| `S04-08` | Modo zurdo y selector de postura de mano | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-UI-108`) |
| `S04-09` | Conmutación fluida entre teclado, selección y lápiz | Sí | Sí | Sí | Falta: 1; Sin revisar (1 a medias) — No cambia solo entre teclado y lápiz. | `ON-INK-028`, `ON-UI-109` |
| `S04-10` | Ventana de zoom para caligrafía con avance automático | Sí | Sí | Sí | Conectado (3/3) — Solo funciona en modo páginas | `GN-INK-024`, `NT-INK-019`, `NS-INK-031` |
| `S04-11` | Escritura nativa con lápiz del iPad a baja latencia | Sí | Sí | Sí | Falta: 4; Sin revisar (3 a medias) — Compilar la app en GitHub Actions y probarla en el simulador del iPad: nunca se compiló (falta assets/ro… | `NT-INK-027`, `NF-INK-020` (+5 más; 7 filas) |

## 5. Reconocimiento y tinta inteligente

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S05-01` | Conversión de manuscrito a texto mecanografiado (ES/EN) | Sí | Sí | Sí | Conectado: 6; Sin revisar (3 a medias) — Pasarle el idioma (es/en) y reconocer en segundo plano para la búsqueda. | `GN-INK-020`, `NT-INK-028` (+7 más; 9 filas) |
| `S05-02` | Indexación de manuscrito en segundo plano para búsqueda inmediata | Sí | Sí | Sí | Sin revisar (2 a medias) — Solo encuentra lo manuscrito después de convertirlo a mano con HTR | `ON-ORG-012`, `NS-ORG-017` |
| `S05-03` | Corrección ortográfica manuscrita no destructiva (sugerir sin borrar tu letra) | — | Sí | — | Simulado (1/1) — Debe sugerir sin tocar la tinta | `GN-INK-021` |
| `S05-04` | Autocompletado predictivo de palabras manuscritas | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-INK-109`) |
| `S05-05` | Reestilizar y limpiar la caligrafía conservando el estilo propio (Restyle) | — | Sí | — | Falta (3/3) — Solo suaviza y endereza trazos | `GN-INK-023`, `AP-INK-022`, `AP-INK-023` |
| `S05-06` | Reflujo de palabras manuscritas al cambiar el ancho de caja o página | — | Sí | — | Falta (1/1) — No está comprobado que reacomode las palabras manuscritas al cambiar el ancho. | `GN-INK-022` |
| `S05-07` | Selección inteligente de palabras manuscritas como si fueran texto | — | Sí | — | Falta (1/1) — No existe la selección de palabras manuscritas como si fueran texto. | `AP-INK-020` |
| `S05-08` | Conversión de tinta manuscrita a ecuación estructurada | Sí | Sí | Sí | Falta: 1; Sin revisar (1 a medias, 5 pendientes, 5 rechazadas 27-nov) — No hay reconocimiento de ecuaciones manuscritas en 2D (fracciones, exponentes). | `ON-INK-025`, `NT-EDIT-036` (+5 más; 7 filas) |
| `S05-09` | Conversión de diagramas dibujados a formas y conectores editables | — | Sí | — | Falta: 1; Sin revisar (1 a medias) — No convierte diagramas dibujados en objetos editables. | `MS-INK-022`, `MS-EDIT-028` |
| `S05-10` | Reproducción paso a paso del orden de trazado (Ink Replay) | Sí | — | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-INK-116`) |

## 6. Páginas, papel y lienzo

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S06-01` | Papeles estándar: blanco, rayado, cuadriculado, puntos, Cornell, isométrico y pentagrama | Sí | Sí | Sí | Sin revisar (6 a medias) — 11 patrones de papel reales | `GN-ORG-010`, `NT-ORG-006` (+4 más; 6 filas) |
| `S06-02` | Color de papel, pautas multicolores y espaciado configurable | Sí | Sí | Sí | Sin revisar (4 a medias) — 11 patrones de papel reales | `MS-ORG-010`, `NS-ORG-006` (+2 más; 4 filas) |
| `S06-03` | Plantillas de página reutilizables e importadas desde PDF o imagen | Sí | Sí | Sí | Sin revisar (5 a medias) — Las plantillas son un cuadro de texto en Markdown. | `GN-ORG-008`, `NT-ORG-005` (+3 más; 5 filas) |
| `S06-04` | Combinar distintas plantillas y tamaños dentro del mismo cuaderno | — | Sí | Sí | Sin revisar (2 a medias) — 11 patrones de papel reales | `NF-ORG-005`, `GN-UI-093` |
| `S06-05` | Tamaños de página fijos (A4, Carta, A5, personalizado) y orientación por hoja | Sí | Sí | Sí | Sin revisar (3 a medias) — 11 patrones de papel reales | `MS-ORG-008`, `MS-ORG-009`, `MS-UI-087` |
| `S06-06` | Dirección de desplazamiento vertical continua u horizontal página por página | — | Sí | Sí | Sin revisar (1 a medias, 1 pendiente, 1 rechazada 27-nov) — La opción de desplazamiento horizontal se guarda pero nadie la lee. | `FX-PDF-044`, `FX-UI-090` |
| `S06-07` | Pizarra infinita 2D (Whiteboard) con zoom libre y minimapa | — | Sí | — | Conectado: 1; Sin revisar (4 a medias) — Zoom de la ventana arreglado el 28-nov (no hacía nada desde 54e1a94) y probado con WindowCommandsTest | `MS-ORG-003`, `MS-INK-025` (+3 más; 5 filas) |
| `S06-08` | Página con espacio libre que se expande automáticamente abajo y a la derecha | Sí | — | — | Conectado: 1; Sin revisar (3 a medias) — Probar en la pizarra infinita con el lápiz real. | `ON-EDIT-031`, `ON-INK-027` (+2 más; 4 filas) |
| `S06-09` | Gestor de páginas con miniaturas con tinta, arrastrar para reordenar y mover entre secciones | Sí | Sí | Sí | Sin revisar (4 a medias, 4 pendientes, 4 rechazadas 27-nov) — Reordenar y duplicar páginas existen solo en el motor: no hay menú ni atajo (duplicar solo desde MCP y p… | `GN-ORG-005`, `NT-ORG-009` (+6 más; 8 filas) |
| `S06-10` | Filtrar miniaturas de páginas por «solo con anotaciones» o «solo con marcador» | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-ORG-110`) |
| `S06-11` | Insertar, duplicar y eliminar páginas en cuadernos y PDF | Sí | Sí | Sí | Sin revisar (5 a medias) — Reordenar y duplicar páginas existen solo en el motor: no hay menú ni atajo (duplicar solo desde MCP y p… | `GN-ORG-006`, `FX-EDIT-057` (+3 más; 5 filas) |
| `S06-12` | Gesto «tirar al final para añadir página» y acción «Limpiar anotaciones de la página» | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-ORG-111`) |
| `S06-13` | Rotar páginas individuales en incrementos de 90° | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-ORG-112`) |
| `S06-14` | Encabezado automático de página con título editable y fecha/hora | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-ORG-117`) |
| `S06-15` | Fijar PDF o imagen como fondo bloqueado para anotar encima sin desplazarlo | Sí | Sí | Sí | Sin revisar (5 a medias) — Buena fidelidad con Windows.Data.Pdf, pero rasteriza la página entera con tope de 2600 px (borroso sobre… | `NT-PDF-042`, `NF-EDIT-034` (+3 más; 5 filas) |
| `S06-16` | Marcadores de páginas favoritas y vista dedicada de marcadores | Sí | Sí | Sí | Sin revisar (4 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `OB-ORG-014`, `NS-ORG-010` (+2 más; 4 filas) |
| `S06-17` | Esquema propio del cuaderno multinivel y plegable | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-ORG-113`) |
| `S06-18` | Planificadores y agendas académicas con pestañas e hipervínculos internos | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-ORG-100`) |
| `S06-19` | Portadas personalizadas y dibujo directo sobre la portada | Sí | Sí | Sí | Sin revisar (6 pendientes, 5 rechazadas 27-nov) — El color de portada se guarda pero no se dibuja en ningún sitio. | `GN-ORG-002`, `NF-ORG-003` (+4 más; 6 filas) |

## 7. Objetos y contenido en la página

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S07-01` | Cajas y contenedores de texto enriquecido con formato completo | Sí | Sí | Sí | Sin revisar (11 a medias, 1 rechazada 27-nov) — Se dibuja segmento a segmento con alfa 98: los segmentos se enciman y el trazo sale casi opaco, en panta… | `GN-EDIT-026`, `NT-EDIT-029` (+9 más; 11 filas) |
| `S07-02` | Copiar formato (brocha de formato), subíndices, superíndices y limpiar formato | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-118`) |
| `S07-03` | Importación de fuentes propias (.ttf / .otf) y guardar estilo predeterminado de caja de texto | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-114`) |
| `S07-04` | Estilos jerárquicos de títulos, subtítulos y párrafos | Sí | Sí | Sí | Sin revisar (6 a medias) | `MS-ORG-011`, `MS-ORG-012` (+4 más; 6 filas) |
| `S07-05` | Listas con viñetas, numeradas, casillas de verificación y sangrías | Sí | Sí | Sí | Sin revisar (6 a medias) | `GN-EDIT-036`, `MS-ORG-013` (+4 más; 6 filas) |
| `S07-06` | Documentos de texto estructurados con comandos de barra inclinada (/) y secciones plegables | — | Sí | Sí | Falta: 2; Sin revisar (8 a medias) — No hay bloques de dibujo dentro de un documento de texto. | `GN-EDIT-035`, `MS-ORG-002` (+8 más; 10 filas) |
| `S07-07` | Bloques de código con resaltado de sintaxis y bloques de cita | — | Sí | Sí | Sin revisar (4 a medias) | `OB-EDIT-026`, `OB-EDIT-027` (+2 más; 4 filas) |
| `S07-08` | Corrector ortográfico y subrayado de errores en texto mecanografiado | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-119`) |
| `S07-09` | Tablas editables en la página (insertar/borrar filas, sombrear celdas, ordenar) y gráficos básicos | Sí | Sí | Sí | Sin revisar (4 a medias) | `GN-EDIT-037`, `ON-EDIT-034` (+2 más; 4 filas) |
| `S07-10` | Hoja de cálculo incrustada con vista previa viva en la página | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-120`) |
| `S07-11` | Imágenes incrustadas (recorte rectangular, rotación, opacidad y anotar encima con tinta anclada) | Sí | Sí | Sí | Conectado: 1; Sin revisar (12 a medias) — La ventana ancla al último objeto que no es tinta, sin dejar elegir a cuál | `GN-EDIT-027`, `NT-EDIT-030` (+11 más; 13 filas) |
| `S07-12` | Recorte no destructivo a mano alzada (máscara de lazo libre) sobre imágenes | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-EDIT-115`) |
| `S07-13` | Ajuste dinámico de flujo de texto alrededor de imágenes y recortes | — | — | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-EDIT-101`) |
| `S07-14` | Escaneo de documentos y texto con cámara y corrección de perspectiva | Sí | Sí | Sí | Sin revisar (5 a medias, 3 rechazadas 27-nov) — La rectificación usa esquinas fijas (recorte del 4 %): no las detecta ni deja moverlas. | `NT-EDIT-037`, `AP-EDIT-037` (+3 más; 5 filas) |
| `S07-15` | Soporte de GIF animados e imágenes enriquecidas | — | — | Sí | Sin revisar (1 a medias) | `NT-EDIT-031` |
| `S07-16` | Pegatinas (stickers), fragmentos guardados y colecciones importables/exportables de elementos | — | Sí | Sí | Sin revisar (5 a medias) | `GN-EDIT-029`, `FX-EDIT-054` (+3 más; 5 filas) |
| `S07-17` | Notas adhesivas (sticky notes) sobre la página y exportables | — | Sí | Sí | Sin revisar (4 a medias) | `GN-EDIT-030`, `FX-EDIT-050` (+2 más; 4 filas) |
| `S07-18` | Capas independientes: crear, ocultar, mostrar, bloquear, reordenar y elegir cuáles exportar | — | Sí | — | Sin revisar (9 a medias) — Capas reales (crear, ocultar, ordenar) | `GN-EDIT-032`, `GN-EDIT-033` (+7 más; 9 filas) |
| `S07-19` | Bloquear objetos individuales para evitar ediciones o desplazamientos accidentales | — | Sí | Sí | Sin revisar (1 a medias) | `GN-EDIT-031` |
| `S07-20` | Menú contextual flotante junto al objeto seleccionado | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-UI-116`) |
| `S07-21` | Hipervínculos externos e internos (a sitios web, secciones, páginas y otros cuadernos) | Sí | Sí | Sí | Sin revisar (12 a medias) | `GN-LINK-061`, `GN-LINK-062` (+10 más; 12 filas) |
| `S07-22` | Copiar enlace profundo a un párrafo, contenedor u objeto concreto de la página | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-LINK-121`) |
| `S07-23` | Archivos adjuntos incrustados y lista de anexos de la nota | Sí | — | — | Sin revisar (9 a medias) — Buena fidelidad con Windows.Data.Pdf, pero rasteriza la página entera con tope de 2600 px (borroso sobre… | `ON-EDIT-037`, `ON-PDF-048` (+7 más; 9 filas) |
| `S07-24` | Copias impresas de documentos insertadas como páginas anotables con OCR | Sí | — | — | Sin revisar (4 a medias) — Copias impresas de PDF, Word y PowerPoint con Office por COM (requiere Office instalado) | `ON-EDIT-038`, `ON-PDF-045` (+2 más; 4 filas) |
| `S07-25` | Recorte rápido de pantalla insertado en la nota | Sí | — | — | Sin revisar (1 a medias) | `ON-EDIT-041` |
| `S07-26` | Clips de vídeo, multimedia y embebidos interactivos en la página | Sí | Sí | — | Sin revisar (4 a medias) | `ON-EDIT-040`, `NO-EDIT-025` (+2 más; 4 filas) |
| `S07-27` | Bloques de ecuaciones mecanografiadas en notación matemática 2D / LaTeX | Sí | Sí | — | Sin revisar (3 a medias) — Motor CAS real para expresiones escritas con teclado (evalúa, resuelve y balancea química) | `MS-EDIT-029`, `OB-EDIT-028`, `AP-MATH-055` |
| `S07-28` | Selector visual de símbolos matemáticos, letras griegas y operadores físicos | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-MATH-122`) |
| `S07-29` | Insertar sello rápido de fecha y hora actual en el cursor | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EDIT-123`) |
| `S07-30` | Pegar contenido enriquecido desde aplicaciones ofimáticas conservando estructura | Sí | — | — | Sin revisar (4 a medias) | `ON-EDIT-043`, `ON-EDIT-044` (+2 más; 4 filas) |
| `S07-31` | Buscar y reemplazar texto dentro de la nota abierta | Sí | Sí | Sí | Sin revisar (1 a medias) — Ctrl+F y F3 buscan en el documento abierto | `AP-EDIT-042` |

## 8. Organización y biblioteca

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S08-01` | Crear cuadernos y notas rápidas en blanco | Sí | Sí | Sí | Sin revisar (10 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `GN-ORG-001`, `NT-ORG-004` (+8 más; 10 filas) |
| `S08-02` | Jerarquía completa: cuaderno → grupo de secciones → sección → página → subpágina | Sí | — | — | Sin revisar (7 a medias) | `ON-ORG-002`, `ON-ORG-003` (+5 más; 7 filas) |
| `S08-03` | Carpetas, subcarpetas, divisores y materias con color | Sí | Sí | Sí | Sin revisar (11 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `GN-ORG-004`, `NT-ORG-002` (+9 más; 11 filas) |
| `S08-04` | Icono o símbolo personalizado por carpeta | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-ORG-117`) |
| `S08-05` | Biblioteca visual con portadas reales y miniaturas en cuadrícula o lista | — | Sí | Sí | Sin revisar (12 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `GN-ORG-003`, `NT-ORG-001` (+10 más; 12 filas) |
| `S08-06` | Ordenar y agrupar por nombre, fecha, tema o prioridad, y filtrar PDF frente a notas | Sí | Sí | Sí | Sin revisar (6 a medias) — Etiquetas en la biblioteca y propiedades YAML escritas a mano. | `NF-ORG-012`, `NF-ORG-013` (+4 más; 6 filas) |
| `S08-07` | Favoritos, notas fijadas y documentos recientes | Sí | Sí | Sí | Sin revisar (7 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `GN-ORG-007`, `FX-ORG-005` (+5 más; 7 filas) |
| `S08-08` | Etiquetas de tareas (Pendiente, Importante, Pregunta), etiquetas personalizadas con atajo y etiquetas anidadas | Sí | — | — | Sin revisar (12 a medias) — Etiquetas en la biblioteca y propiedades YAML escritas a mano. | `NF-ORG-006`, `NF-ORG-007` (+10 más; 12 filas) |
| `S08-09` | Panel de resumen de etiquetas (agrupar pendientes de todos los cuadernos y crear página resumen) | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-ORG-124`) |
| `S08-10` | Papelera con restauración de páginas, secciones y cuadernos | Sí | Sí | Sí | Sin revisar (2 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `FX-ORG-007`, `OB-ORG-019` |
| `S08-11` | Duplicar, mover y fusionar cuadernos completos | Sí | Sí | Sí | Sin revisar (1 pendiente, 1 rechazada 27-nov) — Duplicar y fusionar documentos solo cambian metadatos. | `FX-ORG-012` |
| `S08-12` | Historial local de versiones por página con restauración | Sí | — | Sí | Sin revisar (6 a medias) — Instantáneas locales. | `ON-ORG-016`, `ON-SYNC-077` (+4 más; 6 filas) |
| `S08-13` | Pestañas de documentos, cambiador rápido y dos notas lado a lado con arrastre entre ambas (Multi-Note / Split View) | Sí | Sí | Sí | Sin revisar (13 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `NT-ORG-010`, `GN-UI-091` (+11 más; 13 filas) |
| `S08-14` | Protección por contraseña de notas individuales | — | Sí | Sí | Sin revisar (2 a medias, 2 rechazadas 27-nov) — «Bloquear nota» solo guarda un hash PBKDF2 y una marca: no cifra el contenido. | `AP-SYNC-082`, `AP-COL-076` |
| `S08-15` | Contraseña independiente por sección, divisor o cuaderno con bloqueo por inactividad | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-SYNC-125`) |

## 9. Búsqueda

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S09-01` | Búsqueda global en títulos, texto, manuscrito, PDF, OCR de imágenes y audio transcrito | Sí | Sí | Sí | Sin revisar (4 a medias, 9 pendientes, 9 rechazadas 27-nov) — La «búsqueda global» es un cuadro de texto con sintaxis +cuaderno: que solo ve lo indexado en esa sesión | `GN-ORG-009`, `NT-ORG-003` (+11 más; 13 filas) |
| `S09-02` | Buscar dentro de PDF y escritura sobre PDF resaltando coincidencias | Sí | Sí | Sí | Sin revisar (3 a medias) — La capa de texto es estimada (ancho = 0,52 x tamaño x caracteres | `GN-PDF-042`, `GN-PDF-046`, `FX-PDF-043` |
| `S09-03` | Filtros de búsqueda por etiqueta, propiedades, fecha y carpetas inteligentes | Sí | Sí | — | Sin revisar (5 a medias) — Etiquetas en la biblioteca y propiedades YAML escritas a mano. | `NF-ORG-010`, `NF-ORG-011` (+3 más; 5 filas) |

## 10. PDF y documentos

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S10-01` | Importar y anotar con fluidez documentos PDF multipágina pesados (hasta 1 GB) | Sí | Sí | Sí | Conectado: 1; Sin revisar (18 a medias) — Probar sobre un PDF con el lápiz real. | `MS-ORG-004`, `GN-PDF-038` (+17 más; 19 filas) |
| `S10-02` | Importar documentos de Word, diapositivas PowerPoint y hojas Excel como páginas | Sí | Sí | Sí | Sin revisar (7 a medias) — Copias impresas de PDF, Word y PowerPoint con Office por COM (requiere Office instalado) | `GN-PDF-045`, `NT-PDF-040` (+5 más; 7 filas) |
| `S10-03` | Seleccionar, copiar y resaltar/subrayar texto real del PDF | — | Sí | Sí | Falta: 1; Sin revisar (2 a medias, 2 rechazadas 27-nov) — Comprobar que las marcas hechas con gestos entren al deshacer | `NF-PDF-045`, `FX-PDF-033`, `FX-INK-026` |
| `S10-04` | Navegar y editar índices (outlines), hipervínculos internos y saltos de página del PDF | — | Sí | Sí | Sin revisar (5 a medias, 1 pendiente) — Muestra el índice, pero los destinos con nombre (LaTeX) llevan a la página 1 y no se pueden crear marcad… | `GN-PDF-040`, `GN-PDF-041` (+4 más; 6 filas) |
| `S10-05` | Rellenar campos interactivos de formularios PDF (AcroForm) | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-PDF-118`) |
| `S10-06` | Firmar formularios y documentos escaneados con tu trazo real | — | Sí | Sí | Sin revisar (2 a medias, 2 rechazadas 27-nov) — La firma con tinta usa una trayectoria fija, no tu firma. | `MS-PDF-045`, `AP-PDF-046` |
| `S10-07` | Censura permanente de PDF (eliminación real de texto e imágenes bajo el área censurada) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-PDF-119`) |
| `S10-08` | Exportar PDF con o sin anotaciones, editable (/Annots), aplanado, por rango o por lote | Sí | Sí | Sí | Sin revisar (30 a medias, 1 pendiente, 1 rechazada 27-nov) — El «PDF editable» añade el .cudoc en hexadecimal después de %%EOF | `GN-PDF-043`, `GN-PDF-044` (+29 más; 31 filas) |
| `S10-09` | Lectura de documento y cuaderno lado a lado con visor secundario y enlaces a la fuente | — | Sí | Sí | Sin revisar (13 a medias, 4 rechazadas 27-nov) — Visor emergente y extracción de fragmentos presentes. | `FX-PDF-028`, `FX-PDF-031` (+11 más; 13 filas) |

## 11. Matemáticas

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S11-01` | Reconocimiento de fracciones, potencias, sumatorias, integrales, matrices, símbolos griegos y química | Sí | Sí | Sí | Sin revisar (8 a medias, 6 pendientes, 6 rechazadas 27-nov) — Composición de ecuaciones desde LaTeX escrito. | `GN-MATH-049`, `GN-MATH-051` (+12 más; 14 filas) |
| `S11-02` | Resolver ecuaciones, reutilizar variables y explicar pasos con verificación simbólica | Sí | Sí | — | Sin revisar (9 a medias) — Tutor y «Revisar mi trabajo» reales: con IA si hay proveedor | `GN-MATH-052`, `MS-MATH-054` (+7 más; 9 filas) |
| `S11-03` | Generar gráficas 2D interactivas a partir de ecuaciones escritas | Sí | Sí | — | Sin revisar (2 a medias) — Motor de gráficas presente. | `ON-MATH-056`, `AP-MATH-054` |
| `S11-04` | Generar cuestionario de práctica similar a partir de la ecuación resuelta | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-MATH-126`) |
| `S11-05` | Configuración matemática de grados/radianes y precisión decimal | Sí | Sí | — | Sin revisar (3 a medias) — Motor CAS real para expresiones escritas con teclado (evalúa, resuelve y balancea química) | `MS-MATH-055`, `MS-MATH-056`, `MS-UI-091` |

## 12. Audio, video y voz

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S12-01` | Grabar audio en la nota eligiendo micrófono y compresión eficiente (< 30 MB/h) | Sí | Sí | Sí | Sin revisar (16 a medias, 4 rechazadas 27-nov) — Graba con WinMM (16 kHz mono sin comprimir: unos 115 MB por hora dentro del .cudoc) sin elegir micrófono. | `GN-AUD-054`, `NT-AUD-049` (+14 más; 16 filas) |
| `S12-02` | Capturar audio del sistema (loopback) para clases virtuales y reuniones de escritorio | — | — | Sí | Sin revisar (1 a medias, 1 pendiente, 1 rechazada 27-nov) — Solo graba el micrófono | `NT-AUD-058`, `NT-UI-097` |
| `S12-03` | Pausar y reanudar grabación manteniendo el reloj sincronizado con los trazos | Sí | Sí | Sí | Sin revisar (1 a medias) — La pausa descarta audio pero el reloj de los trazos sigue corriendo: se desincroniza. | `FX-AUD-065` |
| `S12-04` | Sincronización trazo ↔ audio: tocar cualquier palabra salta al instante exacto grabado | Sí | Sí | Sí | Sin revisar (11 a medias, 4 rechazadas 27-nov) — Reproduce la escritura por tiempo, pero no hay vínculo entre cada trazo y su grabación: el reloj de traz… | `GN-AUD-055`, `NT-AUD-050` (+9 más; 11 filas) |
| `S12-05` | Animar los trazos progresivamente al ritmo de la reproducción de audio | — | Sí | Sí | Sin revisar (1 a medias, 1 rechazada 27-nov) — Reproduce la escritura por tiempo, pero no hay vínculo entre cada trazo y su grabación: el reloj de traz… | `FX-AUD-062` |
| `S12-06` | Velocidad de reproducción 0,5–3× sin alterar el tono y saltos rápidos (±15 s) | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-AUD-102`) |
| `S12-07` | Ecualizador de audio, realce de voz lejana de aula (Voice Boost) y reducción de ruido ambiente | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-AUD-103`) |
| `S12-08` | Editor no destructivo de clips de audio (recortar extremos, dividir, combinar y reordenar) | — | — | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-AUD-104`) |
| `S12-09` | Gestión de múltiples grabaciones por nota y vista global de grabaciones | Sí | Sí | Sí | Sin revisar (2 a medias) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `NS-ORG-013`, `NS-AUD-061` |
| `S12-10` | Transcripción en vivo y diferida con marcas de tiempo clicables e indexadas | Sí | Sí | Sí | Sin revisar (10 a medias, 2 pendientes) — whisper-cli o SAPI no vienen incluidos: hay que indicar ejecutable y modelo. | `GN-AUD-056`, `GN-AUD-057` (+10 más; 12 filas) |
| `S12-11` | Diarización e identificación de múltiples hablantes en la grabación | — | — | Sí | Sin revisar (2 pendientes, 2 rechazadas 27-nov) — Altura de voz más k-means con k=2: máximo 2 «hablantes» | `NT-AUD-055`, `NO-AUD-072` |
| `S12-12` | Resumen automático, acta de reunión y puntos de acción desde el audio | — | Sí | Sí | Sin revisar (7 a medias, 3 pendientes, 3 rechazadas 27-nov) — whisper-cli o SAPI no vienen incluidos: hay que indicar ejecutable y modelo. | `GN-AUD-058`, `GN-AUD-059` (+8 más; 10 filas) |
| `S12-13` | Vincular grabaciones y notas de reunión con eventos del calendario | — | Sí | Sí | Sin revisar (4 a medias) — Importa archivos .ics locales | `GN-AUD-060`, `NO-AUD-073` (+2 más; 4 filas) |
| `S12-14` | Importar archivos de audio externos (MP3, M4A/AAC, WAV, Opus) | Sí | Sí | Sí | Sin revisar (4 a medias) — Graba con WinMM (16 kHz mono sin comprimir: unos 115 MB por hora dentro del .cudoc) sin elegir micrófono. | `ON-EDIT-039`, `ON-AUD-060` (+2 más; 4 filas) |
| `S12-15` | Dictado por voz a texto en cualquier bloque o caja de texto | Sí | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-AUD-127`) |
| `S12-16` | Lectura en voz alta y Lector Inmersivo con resaltado palabra por palabra | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-AUD-128`) |

## 13. Estudio e IA

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S13-01` | Preguntar a la nota o a todo el cuaderno con respuestas fundamentadas y citas | Sí | Sí | Sí | Sin revisar (12 a medias, 1 pendiente, 1 rechazada 27-nov) — 13 proveedores reales (Gemini, OpenAI, Anthropic, Ollama y otros) con llamada WinHTTP y claves cifradas… | `GN-AI-065`, `NT-AI-064` (+11 más; 13 filas) |
| `S13-02` | Resumir apuntes, páginas extensas y documentos PDF | Sí | Sí | Sí | Sin revisar (5 a medias, 1 pendiente, 5 rechazadas 27-nov) — Sin proveedor, el «resumen» pega los 8 primeros textos y los marca como «DimensionallyVerified». | `NT-AI-060`, `MS-AI-059` (+4 más; 6 filas) |
| `S13-03` | Asistencia multimodal sobre escritura manuscrita, imágenes y audio | Sí | Sí | Sí | Sin revisar (3 a medias) — La IA solo recibe texto: hay que convertir lo manuscrito antes. | `GN-AI-072`, `GN-AI-073`, `NT-AI-066` |
| `S13-04` | Tarjetas de estudio (flashcards) con algoritmo de repetición espaciada (texto, imagen y tinta) | — | Sí | Sí | Sin revisar (2 a medias) — Tarjetas SM-2 reales, con IA o por el patrón «Término: definición». | `NT-AI-063`, `NS-AI-066` |
| `S13-05` | Importar e intercambiar mazos de estudio (Anki .apkg, CSV, TSV y conjuntos propios) | — | Sí | Sí | Sin revisar (2 a medias) | `GN-EXT-087`, `GN-EXT-088` |
| `S13-06` | Generador de cuestionarios en modos Práctica, Memorizar y Examen simulado | — | Sí | Sí | Sin revisar (3 a medias) — Cuestionario heurístico sin IA. | `GN-AI-066`, `NT-AI-062`, `MS-AI-061` |
| `S13-07` | Seguimiento de minutos de estudio e indicadores de dominio (Learn) | — | — | Sí | Sin revisar (2 a medias) | `NT-AI-067`, `NT-AI-068` |
| `S13-08` | Redacción asistida: borradores, reescritura, corrección gramatical y traducción | Sí | Sí | — | Sin revisar (5 a medias, 3 pendientes) — 13 proveedores reales (Gemini, OpenAI, Anthropic, Ollama y otros) con llamada WinHTTP y claves cifradas… | `GN-AI-067`, `GN-AI-068` (+6 más; 8 filas) |
| `S13-09` | «Termina mis notas»: fusionar apuntes parciales de clase y transcripción en un apunte completo | — | — | Sí | Falta (nueva, Pendiente) | **NUEVA** (`NT-AI-105`) |
| `S13-10` | Generación de listas de tareas, planes de estudio e imágenes/diagramas con IA | Sí | Sí | — | Sin revisar (9 pendientes) | `GN-AI-070`, `GN-AI-071` (+7 más; 9 filas) |
| `S13-11` | Cronómetro y temporizador de cuenta regresiva en el lienzo (Time Keeper / Pomodoro) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`GN-UI-120`) |

## 14. Sincronización, respaldo y seguridad

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S14-01` | Sincronización automática multiplataforma de cuadernos (Windows ↔ iPad) | Sí | Sí | Sí | Sin revisar (12 a medias, 18 pendientes, 6 rechazadas 27-nov) — No está bloqueado: para uso personal basta una carpeta compartida (OneDrive o iCloud Drive) con el mismo… | `GN-SYNC-080`, `GN-SYNC-081` (+28 más; 30 filas) |
| `S14-02` | Uso completo sin cuenta ni conexión y fusión sin pérdida al reconectar | Sí | Sí | Sí | Sin revisar (10 a medias, 3 pendientes, 2 rechazadas 27-nov) — Funciona sin cuenta ni conexión porque todo es local. | `MS-SYNC-074`, `NF-SYNC-056` (+11 más; 13 filas) |
| `S14-03` | Respaldo automático unilateral en nubes externas (Drive, OneDrive, Dropbox, WebDAV) y restauración | — | Sí | Sí | Sin revisar (15 a medias, 3 pendientes, 3 rechazadas 27-nov) — Autoguardado, borradores y WAL reales (fase 1 de concentracion) | `NT-SYNC-080`, `MS-SYNC-071` (+16 más; 18 filas) |
| `S14-04` | Historial de versiones en la nube y cifrado de extremo a extremo | Sí | Sí | Sí | Sin revisar (3 a medias, 2 pendientes) — Instantáneas locales. | `NT-COL-073`, `NT-COL-074` (+3 más; 5 filas) |
| `S14-05` | Desbloqueo biométrico real de notas protegidas (Windows Hello / biometría del iPad) | Sí | Sí | Sí | Sin revisar (1 pendiente) | `AP-SYNC-083` |
| `S14-06` | Visor web en la nube para enlaces compartidos y consulta desde navegador | Sí | Sí | Sí | Sin revisar (1 a medias, 4 pendientes, 1 rechazada 27-nov) — Publica un sitio HTML estático local con las notas marcadas publish: true. | `NT-SYNC-082`, `NO-SYNC-090` (+3 más; 5 filas) |

## 15. Compartir, colaborar y enseñar

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S15-01` | Compartir cuadernos o páginas mediante enlace público o privado (lectura / edición) | Sí | Sí | Sí | Sin revisar (5 a medias, 8 pendientes, 6 rechazadas 27-nov) — El servidor HTTP de red local es real pero solo expone título, número de páginas y comentarios, no el co… | `GN-COL-074`, `GN-COL-075` (+11 más; 13 filas) |
| `S15-02` | Colaboración simultánea en tiempo real con presencia y cambios por autor | Sí | Sí | Sí | Sin revisar (2 a medias, 6 pendientes, 5 rechazadas 27-nov) — El servidor HTTP de red local es real pero solo expone título, número de páginas y comentarios, no el co… | `GN-COL-076`, `NT-COL-070` (+6 más; 8 filas) |
| `S15-03` | Seguimiento colaborativo: páginas no leídas, ediciones recientes por rango de fechas y buscar/ocultar iniciales de autor | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-COL-129`) |
| `S15-04` | Comentarios anclados, menciones de personas e hilos resueltos | Sí | Sí | Sí | Sin revisar (6 a medias) — Comentarios anclados en el documento | `GN-COL-077`, `NT-COL-071` (+4 más; 6 filas) |
| `S15-05` | Invitación de colaboradores y permisos granulares (lector, comentarista, editor) | Sí | Sí | — | Sin revisar (4 pendientes, 4 rechazadas 27-nov) — El servidor HTTP de red local es real pero solo expone título, número de páginas y comentarios, no el co… | `ON-COL-082`, `NO-COL-059` (+2 más; 4 filas) |
| `S15-06` | Compartir copia inmediata en PDF, imagen o formato nativo a otras apps | Sí | Sí | Sí | Sin revisar (5 a medias) — Exporta .cudoc (ZIP con JSON) y .cuadernu-pkg. | `GN-EXT-086`, `MS-EXT-082` (+3 más; 5 filas) |
| `S15-07` | Insertar detalles y asistentes de reunión del calendario, y enviar o recibir páginas por correo | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-EXT-130`) |
| `S15-08` | Modo presentación en pantalla externa (proyección limpia al público con nota de referencia privada en tu pantalla) | Sí | Sí | Sí | Sin revisar (4 a medias) | `NT-EDIT-034`, `GN-COL-078` (+2 más; 4 filas) |
| `S15-09` | Galería comunitaria para publicar y descargar notas, plantillas y material de estudio | — | Sí | Sí | Sin revisar (3 pendientes) | `NT-ORG-011`, `NT-ORG-012`, `NT-COL-075` |
| `S15-10` | Cuaderno de clase (Class Notebook): biblioteca de solo lectura, espacio común y sección por alumno | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-COL-131`) |

## 16. Importar y exportar

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S16-01` | Importar cuadernos nativos .goodnotes con trazos vectoriales, páginas y fondos PDF | — | Sí | — | Sin revisar (1 pendiente, 1 rechazada 27-nov) — No decodifica el formato: heurística protobuf con números de campo adivinados y un esquema JSON inventad… | `GN-EXT-085` |
| `S16-02` | Importar cuadernos .one y paquetes .onepkg (MS-ONESTORE) y sincronización vía Microsoft Graph | Sí | — | — | Sin revisar (1 a medias, 6 pendientes) | `ON-EXT-092`, `ON-EXT-093` (+5 más; 7 filas) |
| `S16-03` | Importar notas nativas .note / NTB de Notability con todas sus páginas y audio sincronizado | — | — | Sí | Sin revisar (3 a medias, 1 pendiente) — Exporta .cudoc (ZIP con JSON) y .cuadernu-pkg. | `NT-PDF-047`, `NT-PDF-048` (+2 más; 4 filas) |
| `S16-04` | Importar y migrar desde Noteshelf (.nsa), MyScript (.nebo) y Evernote (.enex) | — | — | Sí | Sin revisar (5 a medias, 2 pendientes, 1 rechazada 27-nov) — Solo rescata PDF, imágenes, TXT y MD del ZIP | `MS-EXT-075`, `NF-EXT-060` (+5 más; 7 filas) |
| `S16-05` | Exportar páginas como imágenes de alta resolución (PNG, JPEG y SVG vectorial) | Sí | Sí | Sí | Sin revisar (5 a medias) — PNG y SVG | `NT-PDF-045`, `NT-PDF-046` (+3 más; 5 filas) |
| `S16-06` | Importar y exportar DOCX, Markdown, HTML, CSV y texto plano conservando tinta e imágenes | Sí | Sí | — | Sin revisar (11 a medias, 2 rechazadas 27-nov) — DOCX y PPTX llevan una imagen PNG de solo las primeras 12 páginas, con el texto duplicado. | `MS-EXT-076`, `MS-EXT-077` (+9 más; 11 filas) |
| `S16-07` | Impresión directa en Windows e iPad con selección de páginas, escala y márgenes | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-EXT-132`) |
| `S16-08` | Impresora virtual del sistema «Enviar a CuadernU» desde cualquier aplicación | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-EXT-133`) |
| `S16-09` | Recortador web (Web Clipper) con extracción limpia de artículos y plantillas | Sí | — | — | Sin revisar (8 a medias) — Descarga con WinHTTP y limpia etiquetas | `NS-EDIT-043`, `OB-EXT-092` (+6 más; 8 filas) |
| `S16-10` | Importar desde servicios de archivos y menú Compartir del sistema (Share Sheet / Abrir con) | Sí | Sí | Sí | Sin revisar (1 a medias, 1 pendiente) | `FX-EXT-085`, `AP-EXT-090` |

## 17. Interfaz y plataforma

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S17-01` | Barra de herramientas personalizable (elegir, ordenar y ubicar arriba, al lado o flotante) | Sí | Sí | Sí | Conectado: 1 · Falta: 3; Sin revisar (9 a medias) — La paleta flotante llega con el rediseño de la ventana combinada. | `NT-INK-024`, `FX-INK-021` (+11 más; 13 filas) |
| `S17-02` | Mini barra flotante rápida de colores y grosores | — | Sí | Sí | Falta: 1; Sin revisar (1 a medias) — La paleta flotante llega con el rediseño de la ventana combinada. | `NS-INK-027`, `NS-UI-085` |
| `S17-03` | Anclar ventana al borde del escritorio (notas vinculadas), múltiples ventanas simultáneas y modo siempre visible | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-UI-134`) |
| `S17-04` | Modo foco sin distracciones (ocultar barras con atajo o gesto de cuatro dedos) | Sí | Sí | Sí | Conectado: 1; Sin revisar (4 a medias) — El gesto de 4 dedos para salir no existe. | `NS-INK-034`, `NO-UI-119` (+3 más; 5 filas) |
| `S17-05` | Modo oscuro calibrado con inversión opcional de papel claro/oscuro | Sí | Sí | Sí | Sin revisar (3 a medias) — Tema claro y oscuro | `FX-UI-093`, `OB-EDIT-037`, `OB-UI-109` |
| `S17-06` | Paleta de comandos (Ctrl+K), navegación por teclado y atajos personalizables | Sí | Sí | Sí | Sin revisar (8 a medias) — Ctrl+K real | `OB-EDIT-034`, `OB-EDIT-035` (+6 más; 8 filas) |
| `S17-07` | Accesibilidad completa: lector de pantalla (UIA / accesibilidad iPadOS), alto contraste, tamaño del texto y reducir movimiento | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`ON-UI-135`) |
| `S17-08` | Verificador de accesibilidad de las páginas del cuaderno (contraste, orden de lectura y texto alternativo) | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`ON-UI-136`) |
| `S17-09` | Recorrido de bienvenida interactivo y cuaderno de guía rápida en el primer arranque | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`GN-UI-121`) |
| `S17-10` | Aplicaciones nativas de Windows e iPad con acceso rápido de nota flotante desde el sistema | Sí | Sí | Sí | Falta: 1; Sin revisar (9 a medias, 4 pendientes, 2 rechazadas 27-nov) — iPadOS reserva la esquina de Notas Rápidas al sistema | `AP-INK-025`, `GN-UI-095` (+12 más; 14 filas) |

## 18. Opciones y personalizaciones (dominio `SET`)

| ID | Capacidad | ON | GN6 | NT | CuadernU hoy (`vinculos.csv`) | Matriz / Adición |
|---|---|:-:|:-:|:-:|---|---|
| `S18-01` | Ajuste de escritura: mano dominante y postura de muñeca (diestro / zurdo) | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-001`) |
| `S18-02` | Ajuste de escritura: modo táctil («solo el lápiz escribe» frente a «dibujar con el dedo») | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-002`) |
| `S18-03` | Ajuste de escritura: nivel de sensibilidad del rechazo de palma | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-003`) |
| `S18-04` | Ajuste de escritura: interruptor de sensibilidad a la presión y curva de respuesta | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-004`) |
| `S18-05` | Ajuste de escritura: porcentaje de estabilización del trazo por herramienta | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-005`) |
| `S18-06` | Ajuste de escritura: nitidez de punta (0–100 %) de la pluma estilográfica | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-006`) |
| `S18-07` | Ajuste de escritura: acción asignada al doble toque o presión lateral del lápiz | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-007`) |
| `S18-08` | Ajuste de escritura: acción asignada al botón lateral del stylus en Windows | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-008`) |
| `S18-09` | Ajuste de escritura: interruptores independientes para tachar-borrar, rodear-seleccionar y mantener-forma | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-009`) |
| `S18-10` | Ajuste de escritura: resaltador recto automático y renderizado detrás de la tinta | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-010`) |
| `S18-11` | Ajuste de escritura: volver automáticamente a la herramienta previa al levantar el borrador | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-011`) |
| `S18-12` | Ajuste de escritura: modo por defecto del borrador (trazo completo, parcial o solo resaltador) y diámetros | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-012`) |
| `S18-13` | Ajuste de escritura: máscara de tipos seleccionables por el lazo (tinta, texto, imágenes, figuras, comentarios) | — | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-013`) |
| `S18-14` | Ajuste de escritura: altura, factor de escala y margen de avance automático de la ventana de zoom | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-014`) |
| `S18-15` | Ajuste de escritura: activar o desactivar el gesto «tirar al final para añadir página» | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-015`) |
| `S18-16` | Ajuste de documento: plantilla, tamaño y orientación de página por defecto en cuadernos nuevos | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-016`) |
| `S18-17` | Ajuste de documento: color de papel y color/opacidad de pauta por defecto | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-017`) |
| `S18-18` | Ajuste de documento: dirección de desplazamiento por defecto (vertical continuo u horizontal) | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-018`) |
| `S18-19` | Ajuste de documento: mostrar numeración de páginas y posición del indicador | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-019`) |
| `S18-20` | Ajuste de documento: insertar título y fecha/hora automáticamente al crear página | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-020`) |
| `S18-21` | Ajuste de documento: crear cuadernos nuevos con o sin portada inicial | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-021`) |
| `S18-22` | Ajuste de texto: tipografía, tamaño, interlineado y color predeterminados en cajas de texto nuevas | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-022`) |
| `S18-23` | Ajuste de interfaz: tema visual (Porcelana Claro, Grafito Oscuro o del sistema) y papel adaptable | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-023`) |
| `S18-24` | Ajuste de interfaz: color de acento y densidad de espaciado | Sí | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-024`) |
| `S18-25` | Ajuste de interfaz: ubicación de la barra principal (superior, lateral, inferior o flotante) | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-025`) |
| `S18-26` | Ajuste de interfaz: herramientas visibles y su orden en la barra principal | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-026`) |
| `S18-27` | Ajuste de interfaz: ranuras guardadas de plumas favoritas y paletas de colores propias | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-027`) |
| `S18-28` | Ajuste de interfaz: idioma de la aplicación independiente del idioma del sistema (ES/EN) | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-028`) |
| `S18-29` | Ajuste de interfaz: escala tipográfica, reducir movimiento y forzar alto contraste | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-029`) |
| `S18-30` | Ajuste de interfaz: reasignación personalizada de atajos de teclado con detección de conflictos | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-030`) |
| `S18-31` | Ajuste de ventana: modo acoplado al borde del escritorio y mantener ventana siempre visible | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-031`) |
| `S18-32` | Ajuste de audio: selección de micrófono de entrada y captura de audio del sistema | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-032`) |
| `S18-33` | Ajuste de audio: calidad/tasa de bits de grabación y supresión opcional de silencios | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-033`) |
| `S18-34` | Ajuste de audio: realce de voz de aula (Voice Boost) y filtro de ruido ambiente por defecto | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-034`) |
| `S18-35` | Ajuste de audio: transcripción automática al grabar e idioma del modelo de voz | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-035`) |
| `S18-36` | Ajuste de audio: velocidad de reproducción inicial y segundos por salto adelante/atrás | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-036`) |
| `S18-37` | Ajuste de reconocimiento: idiomas activos de manuscrito e indexación automática en segundo plano | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-037`) |
| `S18-38` | Ajuste de matemáticas: modo angular (grados o radianes), cifras decimales y sugerencias automáticas | Sí | Sí | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-038`) |
| `S18-39` | Ajuste de sincronización: cuenta o carpeta activa y frecuencia de sincronización | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-039`) |
| `S18-40` | Ajuste de sincronización: limitar sincronización y respaldos pesados a redes Wi-Fi | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-040`) |
| `S18-41` | Ajuste de respaldo: proveedor de destino, formato (PDF / nativo / ambos) y carpetas excluidas | — | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-041`) |
| `S18-42` | Ajuste de versiones: número máximo y antigüedad de instantáneas locales conservadas | Sí | — | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-042`) |
| `S18-43` | Ajuste de colaboración: mostrar u ocultar iniciales de autor y resaltar cambios no leídos | Sí | — | — | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-043`) |
| `S18-44` | Ajuste de seguridad: contraseña de bloqueo, desbloqueo biométrico y minutos de autocierre por inactividad | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-044`) |
| `S18-45` | Ajuste de privacidad de IA: autorización para enviar imágenes/tinta, selección de proveedor/modelo y modo solo local | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-045`) |
| `S18-46` | Ajuste de exportación: incluir anotaciones, fondo, capas ocultas, hipervínculos, calidad de imagen y plantilla de nombre | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-046`) |
| `S18-47` | Ajuste de inicio: abrir el último cuaderno activo o la biblioteca, y vista inicial por defecto (cuadrícula / lista) | Sí | Sí | Sí | Falta (nueva, Pendiente) | **NUEVA** (`CU-SET-047`) |

## 19. Más allá de OneNote, GoodNotes 6 y Notability (resto de las 987 filas)

| ID | Dominio | Capacidad agrupada | Estado en CuadernU (`vinculos.csv`) | Filas en `matriz_987.csv` |
|---|---|---|---|---|
| `S19-01` | `ORG` | Bóveda local de archivos Markdown, notas diarias, notas con sello único y plantillas con variables | Sin revisar (11 a medias, 2 rechazadas 27-nov) — Bóveda de notas Markdown en %LOCALAPPDATA%\CuadernU\vault, separada de los cuadernos .cudoc. | `OB-ORG-001`, `OB-ORG-003` (+9 más; 11 filas) |
| `S19-02` | `EDIT` | Editor Markdown nativo, vista de lectura, transclusión, notas laterales y fragmentos CSS | Sin revisar (6 a medias, 1 pendiente, 1 rechazada 27-nov) — No hay editor Markdown: solo vista de lectura. | `OB-EDIT-021`, `OB-EDIT-022` (+5 más; 7 filas) |
| `S19-03` | `LINK` | Grafo de conocimiento global y local, backlinks, menciones sin enlazar y enlaces a encabezados/bloques | Sin revisar (14 a medias, 1 rechazada 27-nov) — Grafo dibujado y clicable, pero si la bóveda está vacía inventa las notas «Resumen» y «Formulario». | `OB-LINK-038`, `OB-LINK-039` (+12 más; 14 filas) |
| `S19-04` | `DATA` | Bases de datos estructuradas (tabla, kanban, calendario, galería, lista, cronograma, mapa, relaciones, rollups y fórmulas) | Sin revisar (43 a medias, 4 rechazadas 27-nov) — Motor real (tipos, fórmulas, rollups, filtros). | `OB-DATA-051`, `OB-DATA-052` (+41 más; 43 filas) |
| `S19-05` | `ORG` | Espacios de equipo, wikis colaborativas, bloques sincronizados y tableros tipo Notion | Sin revisar (11 a medias, 3 pendientes, 1 rechazada 27-nov) — Lista con carpetas, etiquetas, favoritos, papelera y carpeta inteligente, guardada en el perfil. | `NO-ORG-007`, `NO-ORG-008` (+12 más; 14 filas) |
| `S19-06` | `AI` | Agentes personalizados, habilidades reutilizables, activadores, automatizaciones y servidor MCP | Sin revisar (8 a medias, 4 pendientes) — 13 proveedores reales (Gemini, OpenAI, Anthropic, Ollama y otros) con llamada WinHTTP y claves cifradas… | `NO-AI-075`, `NO-AI-076` (+10 más; 12 filas) |
| `S19-07` | `COL` | Publicación de sitios estáticos desde bóveda (Obsidian Publish) | Sin revisar (3 a medias, 1 pendiente) — Publica un sitio HTML estático local con las notas marcadas publish: true. | `OB-COL-085`, `OB-COL-086` (+2 más; 4 filas) |
| `S19-08` | `EXT` | Sistema de extensiones/plugins en entorno aislado (sandbox) y modo restringido | Sin revisar (2 a medias, 1 pendiente) | `OB-EXT-099`, `OB-EXT-100`, `OB-EXT-101` |
| `S19-09` | `INK` | Flujos específicos de MyScript y Flexcil (doble toque de conversión, corrección inmediata y modo gestos) | Motor sin conectar: 1 · Falta: 2; Sin revisar (1 a medias) — La conversión de toda la página solo existe por MCP | `MS-INK-020`, `MS-INK-021` (+2 más; 4 filas) |
| `S19-10` | `UI` | Fuera de alcance (No aplica en la matriz): Android congelado, editor web completo y licencias empresariales de terceros | No aplica (42 filas) | `GN-SYNC-083`, `GN-UI-094` (+40 más; 42 filas) |
