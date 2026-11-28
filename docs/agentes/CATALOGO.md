# Catálogo de Capacidades para Agentes de IA (CuadernU)

> Generado automáticamente desde `RegistroComandos`, `RegistroAjustes` y `RegistroInterfaz`.
> **Principio:** paridad total entre persona y agente de IA por MCP, CLI, tubería local y accesibilidad.

## Resumen

| Registro | Cantidad |
|---|---:|
| Comandos totales (`RegistroComandos`) | 378 |
| Comandos estables | 364 |
| Comandos experimentales | 14 |
| Ajustes y personalizaciones (`RegistroAjustes`) | 80 |
| Superficies de interfaz (`RegistroInterfaz`) | 8 |
| Diálogos interactivos | 7 |
| Elementos interactivos auditados sin registro | 0 |

## Ámbitos de Permisos

- `leer`: consultar estado, documento, menús, bitácora y búsquedas.
- `editar_contenido`: dibujar trazos, insertar objetos, editar páginas, capas y bloques STEM.
- `cambiar_ajustes`: temas, herramientas, plumas favoritas, accesibilidad y atajos (siempre reversibles).
- `organizar_biblioteca`: notas diarias, bóveda, etiquetas, pestañas y versiones.
- `exportar_y_compartir`: exportar PDF/DOCX/SVG/Markdown, publicar o activar servidor local.
- `red_e_ia`: consultas a modelos configurados y sincronización con servicios externos.
- `cuenta_y_seguridad`: cifrado, bloqueo por contraseña, claves API y tokens de acceso.

## Comandos Registrados (`RegistroComandos`)

### Academico (2)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `academico.evals_tec` | Academic evals tec | Academic evals tec | - | estable | `leer` | No |
| `academico.matricula_tec` | Academic matricula tec | Academic matricula tec | - | estable | `leer` | No |

### Académico (13)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `academico.sync_tec` | Abrir Centro Académico TEC Digital (solo lectura)... | Academic sync tec | `Ctrl+Shift+T` | estable | `leer` | No |
| `academico.solve_schedule` | Planificador de Horarios en vivo (HorariosTEC)... | Academic solve schedule | `Ctrl+Shift+H` | estable | `leer` | No |
| `academico.search_materials` | Biblioteca Offline y búsqueda en materiales de cursos... | Academic search materials | - | estable | `leer` | No |
| `ia.gemini_sincronizar_tec` | Sincronizar curso o carpeta de TEC Digital a Gemini Notebook... | Sync course to Gemini Notebook | - | estable | `red_e_ia` | Sí |
| `academico.malla_tec` | Malla Curricular interactiva y avance de carrera... | Academic malla tec | - | estable | `leer` | No |
| `academico.notas_tec` | Expediente, estadísticas y registro de notas... | Academic notas tec | - | estable | `leer` | No |
| `academico.calendar_tec` | Calendario unificado de entregas, clases y citas... | Academic calendar tec | - | estable | `leer` | No |
| `academico.plagio_tec` | Trámites, control de plagio y servicios TEC... | Academic plagio tec | - | estable | `leer` | No |
| `conector.sincronizar` | Sincronizar fuentes académicas y bandeja | Sync academic sources and inbox | - | estable | `red_e_ia` | No |
| `bandeja.archivar` | Archivar elemento de la bandeja de entrada | Archive inbox item | - | estable | `organizar_biblioteca` | No |
| `evento.crear` | Crear evento o entrega importante | Create important academic event | - | estable | `organizar_biblioteca` | No |
| `evento.posponer` | Posponer fecha de evento académico | Postpone academic event | - | estable | `organizar_biblioteca` | No |
| `regla.agregar` | Agregar regla automática de organización | Add automatic routing rule | - | estable | `cambiar_ajustes` | No |

### Accesibilidad (7)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `accesibilidad.center` | Centro de Accesibilidad Universal... | A11y center | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.tts_speak` | Leer página o selección en voz alta | A11y tts speak | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.tts_stop` | Detener lectura en voz alta | A11y tts stop | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.reading_ruler` | Alternar Regla de Lectura Enfocada | A11y reading ruler | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.dyslexia_mode` | Alternar Modo Lectura Amigable (Dislexia) | A11y dyslexia mode | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.cycle_tint` | Rotar Tinte de Papel Anti-Fatiga (Sepia/Menta/Lavanda) | A11y cycle tint | - | estable | `cambiar_ajustes` | No |
| `accesibilidad.cycle_colorblind` | Rotar Paleta Segura para Daltonismo (Okabe-Ito) | A11y cycle colorblind | - | estable | `cambiar_ajustes` | No |

### Ajustes (8)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `vista.custom_shortcuts` | Configurar atajos personalizados... | Custom shortcuts | - | estable | `cambiar_ajustes` | No |
| `general.ai_settings` | Configurar IA local (Ollama/OpenAI) y ASR Whisper... | Ai settings | - | estable | `editar_contenido` | No |
| `exportar.keymap_load_theme` | Exportar atajos o cargar perfil de tema (.json)... | Export keymap load theme | - | estable | `exportar_y_compartir` | No |
| `ia.boveda_proveedores` | Proveedores de IA y Bóveda de Claves API... | Manage AI providers and API keys | - | estable | `cuenta_y_seguridad` | Sí |
| `ia.gemini_conectar` | Conectar cuenta personal de Google para Gemini Notebook... | Connect personal Google account for Gemini Notebook | - | estable | `cuenta_y_seguridad` | Sí |
| `ia.gemini_mcp_config` | Configurar conexión para agentes de IA (MCP)... | Gemini notebook mcp config | - | estable | `red_e_ia` | No |
| `ajustes.mostrar_experimentales` | Mostrar u ocultar funciones experimentales | Show or hide experimental features | - | estable | `cambiar_ajustes` | No |
| `ajustes.restaurar` | Restaurar mis ajustes de antes | Restore previous settings | - | estable | `cambiar_ajustes` | No |

### Archivo (15)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `archivo.abrir` | Abrir documento o PDF... | Open document | `Ctrl+O` | estable | `leer` | No |
| `archivo.guardar` | Guardar cuaderno (.cudoc) | Save notebook (.cudoc) | `Ctrl+S` | estable | `editar_contenido` | No |
| `archivo.exportar_pdf` | Exportar a PDF... | Export PDF | `Ctrl+Shift+E` | estable | `exportar_y_compartir` | No |
| `archivo.imprimir` | Imprimir documento... | Print document | `Ctrl+P` | estable | `exportar_y_compartir` | No |
| `importar.migrate_notebook` | Importar / Migrar cuaderno (Goodnotes/Notability/OneNote/.tinta)... | Migrate notebook | - | estable | `editar_contenido` | No |
| `cuaderno.version_history` | Guardar / Ver historial de versiones... | Version history | - | estable | `organizar_biblioteca` | No |
| `cuaderno.conflict_merge` | Conflict merge | Conflict merge | - | estable | `organizar_biblioteca` | No |
| `cuaderno.quick_note` | Crear nota rápida instantánea | Quick note | `Ctrl+Shift+N` | estable | `organizar_biblioteca` | No |
| `cuaderno.new_tab` | New tab | New tab | - | estable | `organizar_biblioteca` | No |
| `cuaderno.next_tab` | Next tab | Next tab | - | estable | `organizar_biblioteca` | No |
| `cuaderno.lan_qr` | Lan qr | Lan qr | - | experimental | `organizar_biblioteca` | Sí |
| `multimedia.insert_printout` | Insertar copia impresa (PDF/Word/PPTX/Excel)... | Insert printout | - | estable | `editar_contenido` | No |
| `cuaderno.open_drafts` | Recuperar borradores (lo que no se guardó)... | Open drafts | - | estable | `organizar_biblioteca` | No |
| `documento.nuevo` | Nuevo documento en blanco | New blank document | - | estable | `editar_contenido` | Sí |
| `documento.titulo` | Cambiar título del documento | Set document title | - | estable | `editar_contenido` | No |

### Asistente (3)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `ia.consultar_citas` | Consultar al cuaderno con citas fundamentadas... | Query notebook with grounded citations | - | estable | `red_e_ia` | No |
| `estudio.auto_quiz_generator` | Iniciar cuestionario interactivo de estudio... | Auto quiz generator | - | estable | `editar_contenido` | No |
| `estudio.translate_selection` | Traducir selección de texto... | Translate selection | - | experimental | `red_e_ia` | No |

### Audio (16)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `audio.replay_toggle` | Reproducir / Detener Ink Replay + Audio | Replay toggle | - | estable | `editar_contenido` | No |
| `audio.rec` | Grabar / Detener audio sincronizado (Mic) | Audio rec | - | estable | `editar_contenido` | No |
| `audio.bookmark` | Audio bookmark | Audio bookmark | - | estable | `editar_contenido` | No |
| `audio.import` | Audio import | Audio import | - | estable | `editar_contenido` | No |
| `audio.transcribe` | Transcribir audio grabado | Audio transcribe | - | estable | `editar_contenido` | No |
| `audio.export_html5` | Audio export html5 | Audio export html5 | - | estable | `exportar_y_compartir` | No |
| `audio.diarize` | Transcribir y diarizar audio multi-hablante | Audio diarize | - | experimental | `editar_contenido` | No |
| `audio.meeting_minutes_ics` | Generar acta de reunión desde archivo .ics... | Meeting minutes ics | - | experimental | `editar_contenido` | No |
| `audio.noise_reduction` | Aplicar filtro de reducción de ruido al audio | Audio noise reduction | - | estable | `editar_contenido` | No |
| `audio.speed_cycle` | Cambiar velocidad de reproducción de audio | Audio speed cycle | - | experimental | `editar_contenido` | No |
| `audio.skip_back` | Audio skip back | Audio skip back | - | estable | `editar_contenido` | No |
| `audio.skip_fwd` | Audio skip fwd | Audio skip fwd | - | estable | `editar_contenido` | No |
| `audio.pause_resume` | Pausar / Reanudar grabación de audio | Audio pause resume | - | estable | `editar_contenido` | No |
| `audio.search_seek` | Buscar palabra en transcripción y saltar... | Audio search seek | - | estable | `editar_contenido` | No |
| `audio.export_wav` | Exportar grabación de audio (.wav)... | Audio export wav | - | estable | `exportar_y_compartir` | No |
| `audio.merge_wav` | Combinar pista de audio externa (.wav)... | Audio merge wav | - | estable | `editar_contenido` | No |

### Automatizaciones (2)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `estudio.auto_extract_tasks_ics` | Extraer Tareas y Entregas a Base de Datos / .ics... | Auto extract tasks ics | - | experimental | `editar_contenido` | No |
| `estudio.auto_post_lecture` | Flujo Post-Audio (Transcribir + Resumir + Tareas) | Auto post lecture | - | estable | `editar_contenido` | No |

### Bases de Datos (8)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `base.insert_structured_db` | Insertar base de datos estructurada (.base) | Insert structured db | - | estable | `editar_contenido` | No |
| `exportar.base_file` | Exportar archivo .base a disco... | Export base file | - | estable | `exportar_y_compartir` | No |
| `importar.base_file` | Importar archivo .base desde disco... | Import base file | - | estable | `editar_contenido` | No |
| `vista.toggle_db_panel` | Mostrar / Ocultar panel interactivo de Base de Datos | Toggle db panel | - | estable | `cambiar_ajustes` | No |
| `base.automation_rules` | Configurar reglas de automatización de base... | Automation rules | - | estable | `editar_contenido` | No |
| `base.db_editor_mgr` | Editor completo de Base de Datos (columnas/fórmulas/vistas)... | Db editor mgr | - | estable | `editar_contenido` | No |
| `base.db_submit_form` | Abrir formulario conectado a Base de Datos... | Db submit form | - | estable | `editar_contenido` | No |
| `base.db_action_button` | Ejecutar botón de acción (automatización)... | Db action button | - | estable | `editar_contenido` | No |

### Biblioteca (1)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `conocimiento.content_views` | Biblioteca y Content Views (Fotos/Audio/Smart Folders) | Content views | - | estable | `organizar_biblioteca` | No |

### Bloques (4)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `stem.add_table` | Insertar tabla o bloque estructurado | Add table | - | estable | `editar_contenido` | No |
| `multimedia.insert_synced_block` | Insertar bloque sincronizado... | Insert synced block | - | estable | `editar_contenido` | Sí |
| `exportar.sticky_notes` | Exportar notas adhesivas... | Export sticky notes | - | estable | `exportar_y_compartir` | No |
| `multimedia.insert_video_clip` | Insertar clip de video reproducible... | Insert video clip | - | estable | `editar_contenido` | No |

### Capas (9)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `capas.add` | Layer add | Layer add | - | estable | `editar_contenido` | No |
| `capas.next` | Layer next | Layer next | - | estable | `editar_contenido` | No |
| `capas.toggle_vis` | Layer toggle vis | Layer toggle vis | - | estable | `editar_contenido` | No |
| `capas.toggle_lock` | Layer toggle lock | Layer toggle lock | - | estable | `editar_contenido` | Sí |
| `capas.teacher_private_layer` | Teacher private layer | Teacher private layer | - | estable | `editar_contenido` | No |
| `capas.manager` | Gestor de capas (reordenar, eliminar, opacidad)... | Layers manager | - | estable | `editar_contenido` | No |
| `capas.eliminar` | Eliminar capa | Delete layer | - | estable | `editar_contenido` | Sí |
| `capas.reordenar` | Reordenar capa | Reorder layer | - | estable | `editar_contenido` | No |
| `capas.opacidad` | Ajustar opacidad de capa | Set layer opacity | - | estable | `editar_contenido` | No |

### Colaboración (5)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `cuaderno.anchored_comments` | Agregar comentario anclado con @menciones... | Anchored comments | - | estable | `organizar_biblioteca` | No |
| `colaboracion.publicar_sitio` | Publicar notas como sitio web estático HTML5... | Publish vault as static HTML5 site | - | estable | `exportar_y_compartir` | Sí |
| `colaboracion.servidor_lan` | Iniciar / Detener servidor colaborativo LAN local | Toggle local LAN collaboration server | - | estable | `exportar_y_compartir` | Sí |
| `vista.toggle_comments_panel` | Ver / Resolver hilos de comentarios anclados | Toggle comments panel | - | estable | `cambiar_ajustes` | No |
| `colaboracion.enlaces_compartidos` | Gestionar enlaces compartidos y permisos de nota... | Manage shared links and permissions | - | experimental | `exportar_y_compartir` | Sí |

### Conocimiento (11)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `conocimiento.fts_search` | Fts search | Fts search | - | estable | `organizar_biblioteca` | No |
| `conocimiento.tag_object_board` | Tag object board | Tag object board | - | estable | `organizar_biblioteca` | No |
| `conocimiento.open_vault_library` | Biblioteca y Bóveda Global | Open vault library | - | experimental | `organizar_biblioteca` | No |
| `conocimiento.open_daily_note` | Abrir o crear Nota Diaria (hoy) | Open daily note | - | estable | `organizar_biblioteca` | No |
| `vista.toggle_graph_view` | Mostrar / Ocultar Vista de Grafo | Toggle graph view | - | estable | `cambiar_ajustes` | No |
| `conocimiento.view_backlinks` | Ver Backlinks y Menciones sin enlazar | View backlinks | - | estable | `organizar_biblioteca` | No |
| `conocimiento.new_template_note` | Crear nota desde plantilla... | New template note | - | estable | `organizar_biblioteca` | No |
| `conocimiento.edit_properties` | Editar propiedades (frontmatter YAML)... | Edit properties | - | estable | `organizar_biblioteca` | No |
| `conocimiento.graph_local_filter` | Grafo local y filtros por etiqueta / carpeta... | Graph local filter | - | estable | `organizar_biblioteca` | No |
| `conocimiento.vault_search_rename` | Buscar en bóveda, filtrar propiedades y renombrar... | Vault search rename | - | estable | `organizar_biblioteca` | No |
| `conocimiento.document_outline` | Esquema de encabezados y contador de palabras... | Document outline | - | estable | `organizar_biblioteca` | No |

### Cuaderno (1)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `conocimiento.note_cover_paper` | Cambiar portada y estilo de papel de la nota... | Note cover paper | - | experimental | `organizar_biblioteca` | No |

### Edicion (3)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `edicion.deshacer` | Undo last action | Undo last action | - | estable | `editar_contenido` | No |
| `edicion.rehacer` | Redo last undone action | Redo last undone action | - | estable | `editar_contenido` | No |
| `busqueda.reemplazar` | Replace matched text | Replace matched text | - | experimental | `editar_contenido` | Sí |

### Elementos (2)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `conocimiento.save_reusable_snippet` | Guardar selección como elemento reutilizable | Save reusable snippet | - | estable | `organizar_biblioteca` | No |
| `multimedia.insert_reusable_snippet` | Insertar elemento / pegatina guardada... | Insert reusable snippet | - | estable | `editar_contenido` | No |

### Estudio (27)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `estudio.add_tape` | Insertar Cinta de Estudio (Ocultar/Revelar)... | Add tape | - | estable | `editar_contenido` | No |
| `estudio.study_deck` | Repasar tarjetas de estudio (SM-2)... | Study deck | - | estable | `editar_contenido` | No |
| `estudio.check_my_work` | Check my work | Check my work | - | estable | `editar_contenido` | No |
| `estudio.teach_me` | Teach me | Teach me | - | estable | `red_e_ia` | No |
| `estudio.summarize_notes` | Summarize notes | Summarize notes | - | estable | `editar_contenido` | No |
| `estudio.local_qa` | Local qa | Local qa | - | estable | `red_e_ia` | No |
| `estudio.exam_variants_lms` | Exam variants lms | Exam variants lms | - | estable | `editar_contenido` | No |
| `exportar.anki_deck` | Exportar mazo de estudio a CSV / TSV / Anki... | Export anki deck | - | estable | `exportar_y_compartir` | No |
| `estudio.study_progress_timer` | Cronómetro y progreso de estudio SM-2... | Study progress timer | - | estable | `editar_contenido` | No |
| `importar.study_deck` | Importar tarjetas de estudio desde CSV / TSV... | Import study deck | - | estable | `editar_contenido` | No |
| `estudio.tutor_paso` | Tutor Paso a Paso (Pistas Socráticas / IA)... | Step-by-step Socratic tutor | - | estable | `red_e_ia` | No |
| `estudio.generar_tarjetas` | Generate SM-2 flashcards and study tapes | Generate SM-2 flashcards and study tapes | - | estable | `red_e_ia` | No |
| `estudio.study_concept_map` | Generar Mapa Conceptual Jerárquico en Lienzo... | Study concept map | - | estable | `editar_contenido` | No |
| `estudio.study_formula_glossary` | Compilar Hoja de Fórmulas y Glosario Automático | Study formula glossary | - | estable | `editar_contenido` | No |
| `estudio.study_pomodoro` | Temporizador Pomodoro Inteligente (25/5, 50/10)... | Study pomodoro | - | estable | `editar_contenido` | No |
| `estudio.study_bibliography_cite` | Study bibliography cite | Study bibliography cite | - | estable | `editar_contenido` | No |
| `ia.gemini_hub` | Abrir centro de sincronización Gemini Notebook... | Gemini notebook hub | - | estable | `red_e_ia` | No |
| `ia.gemini_enviar_cuaderno` | Enviar cuaderno actual a Gemini Notebook... | Send notebook to Gemini Notebook | - | estable | `red_e_ia` | Sí |
| `ia.gemini_open_web` | Abrir cuaderno de Gemini Notebook en el navegador | Gemini notebook open web | - | estable | `red_e_ia` | No |
| `tutor.abrir_pizarra` | Open Interactive Whiteboard Tutor | Open Interactive Whiteboard Tutor | - | estable | `leer` | No |
| `tutor.voz.alternar` | Toggle Tutor voice narration | Toggle Tutor voice narration | - | estable | `cambiar_ajustes` | No |
| `tutor.paso.retroceder` | Rewind Tutor whiteboard step | Rewind Tutor whiteboard step | - | estable | `leer` | No |
| `tutor.hornear_documento` | Bake Tutor session into document | Bake Tutor session into document | - | estable | `editar_contenido` | No |
| `tutor.cargar_pdf_activo` | Load active PDF into Tutor | Load active PDF into Tutor | - | estable | `leer` | No |
| `tutor.pegar_recorte` | Paste clipboard snippet into Tutor | Paste clipboard snippet into Tutor | - | estable | `editar_contenido` | No |
| `tutor.encerrar_preguntar` | Circle region and ask Tutor | Circle region and ask Tutor | - | estable | `red_e_ia` | No |
| `tutor.codigo_qr_ipad` | Show Tutor iPad pairing QR | Show Tutor iPad pairing QR | - | estable | `exportar_y_compartir` | No |

### Estudio PDF (15)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `pdf.combinar` | Combinar varios archivos PDF... | Merge PDFs | - | estable | `editar_contenido` | No |
| `pdf.dividir` | Dividir o extraer páginas de PDF... | Split or extract PDF pages | - | estable | `exportar_y_compartir` | No |
| `pdf.firmar` | Firmar PDF digitalmente (PKCS#7)... | Digitally sign PDF | - | estable | `cuenta_y_seguridad` | Sí |
| `pdf.verificar_firma` | Verify PDF digital signature | Verify PDF digital signature | - | estable | `leer` | No |
| `pdf.ejecutar_ocr` | Ejecutar OCR offline sobre el documento | Run offline OCR on document | - | estable | `editar_contenido` | No |
| `pdf.add_inklink` | Vincular página PDF con lienzo (InkLink) | Add inklink | - | estable | `editar_contenido` | No |
| `pdf.toggle_collapse` | Toggle collapse | Toggle collapse | - | estable | `editar_contenido` | No |
| `pdf.view_attachments` | View attachments | View attachments | - | estable | `editar_contenido` | No |
| `pdf.flexcil_popup_overlay` | Abrir / Ocultar Visor Emergente de Estudio | Flexcil popup overlay | - | estable | `editar_contenido` | No |
| `pdf.flexcil_gesture_mode` | Alternar Modo Gestos / Modo Lápiz | Flexcil gesture mode | - | experimental | `editar_contenido` | No |
| `pdf.selective_pdf_export` | Exportar PDF Selectivo (Editable/Aplanado/Rango)... | Selective pdf export | - | estable | `exportar_y_compartir` | No |
| `pdf.pdf_annotations_mgr` | Gestor de anotaciones, marcadores, metadatos y adjuntos PDF... | Pdf annotations mgr | - | estable | `editar_contenido` | No |
| `pdf.pdf_scroll_direction` | Alternar desplazamiento PDF vertical / horizontal | Pdf scroll direction | - | experimental | `editar_contenido` | No |
| `pdf.scan_rectify_to_pdf` | Rectificar perspectiva de foto escaneada + OCR... | Scan rectify to pdf | - | experimental | `editar_contenido` | No |
| `pdf.censurar_real` | Censurar texto sensible en PDF de forma real | Destructively redact sensitive PDF text | - | estable | `exportar_y_compartir` | Sí |

### General (4)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `general.anchor_ink` | Anchor ink | Anchor ink | - | estable | `editar_contenido` | No |
| `general.custom_ink_color` | Custom ink color | Custom ink color | - | estable | `editar_contenido` | No |
| `general.cycle_geometry_tool` | Cycle geometry tool | Cycle geometry tool | - | estable | `editar_contenido` | No |
| `general.cycle_db_view` | Cycle db view | Cycle db view | - | estable | `editar_contenido` | No |

### Herramientas (3)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `tinta.herramienta.texto` | Herramienta: Caja de texto | Select Text box tool | `T` | estable | `cambiar_ajustes` | No |
| `vista.toggle_ruler` | Mostrar / Ocultar regla graduada | Toggle ruler | - | estable | `cambiar_ajustes` | No |
| `multimedia.global_screen_capture` | Capturar recorte de pantalla del escritorio... | Global screen capture | - | estable | `editar_contenido` | No |

### IA (4)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `ia.crear_en_pagina` | Crear contenido en la página con IA | Create page content with AI | - | estable | `editar_contenido` | No |
| `ia.agente_ejecutar` | Ejecutar tarea del agente en el cuaderno | Run autonomous notebook agent task | - | estable | `editar_contenido` | No |
| `ia.agente_detener` | Detener agente de IA inmediatamente | Stop AI agent immediately | - | estable | `leer` | No |
| `ia.agente_revertir` | Revertir todo lo hecho por el agente | Revert all AI agent edits | - | estable | `editar_contenido` | No |

### Interoperabilidad (23)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `exportar.docx` | Export docx | Export docx | - | estable | `exportar_y_compartir` | No |
| `exportar.pptx` | Export pptx | Export pptx | - | estable | `exportar_y_compartir` | No |
| `importar.docx` | Import docx | Import docx | - | estable | `editar_contenido` | No |
| `importar.pptx` | Import pptx | Import pptx | - | estable | `editar_contenido` | No |
| `importar.pdf_to_canvas` | Import pdf to canvas | Import pdf to canvas | - | estable | `editar_contenido` | No |
| `exportar.circuit` | Export circuit | Export circuit | - | estable | `exportar_y_compartir` | No |
| `importar.image_multi` | Import image multi | Import image multi | - | estable | `editar_contenido` | No |
| `cuaderno.web_clipper_capture` | Capturar URL o página HTML con Web Clipper... | Web clipper capture | - | estable | `organizar_biblioteca` | No |
| `general.json_canvas_export` | Exportar JSON Canvas 1.0 (.canvas)... | Json canvas export | - | estable | `editar_contenido` | No |
| `exportar.svg` | Exportar página actual a SVG vectorial... | Export svg | - | estable | `exportar_y_compartir` | No |
| `exportar.page_image` | Exportar página actual a PNG o JPEG... | Export page image | - | estable | `exportar_y_compartir` | No |
| `importar.json_canvas` | Importar JSON Canvas 1.0 (.canvas)... | Import json canvas | - | estable | `editar_contenido` | No |
| `exportar.onenote_html` | Exportar página a HTML compatible OneNote... | Export onenote html | - | estable | `exportar_y_compartir` | No |
| `importar.universal_pkg` | Importar paquete universal (.cuadernu-pkg/.goodnotes/.note)... | Import universal pkg | - | estable | `editar_contenido` | No |
| `exportar.universal_pkg` | Exportar paquete portable (.cuadernu-pkg)... | Export universal pkg | - | estable | `exportar_y_compartir` | No |
| `importar.xlsx` | Importar hoja de cálculo Excel (.xlsx)... | Import xlsx | - | estable | `editar_contenido` | No |
| `exportar.xlsx` | Exportar documento a Excel (.xlsx)... | Export xlsx | - | estable | `exportar_y_compartir` | No |
| `exportar.csv` | Exportar tablas/datos a CSV... | Export csv | - | estable | `exportar_y_compartir` | No |
| `importar.markdown` | Importar documento Markdown (.md)... | Import markdown | - | estable | `editar_contenido` | No |
| `exportar.markdown` | Exportar documento y resaltados a Markdown (.md)... | Export markdown | - | estable | `exportar_y_compartir` | No |
| `importar.onenote_html` | Importar página HTML / OneNote HTML... | Import onenote html | - | estable | `editar_contenido` | No |
| `exportar.dxf` | Export dxf | Export dxf | - | estable | `exportar_y_compartir` | No |
| `importar.notion_page` | Import notion page | Import notion page | - | estable | `editar_contenido` | No |

### Menus (5)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `menu.interop` | Open Interoperability menu | Open Interoperability menu | - | estable | `leer` | No |
| `menu.stem` | Open Engineering STEM menu | Open Engineering STEM menu | - | estable | `leer` | No |
| `menu.estudio` | Open Study menu | Open Study menu | - | estable | `leer` | No |
| `menu.archivo` | Open File menu | Open File menu | - | estable | `leer` | No |
| `menu.mas` | Open More tools menu | Open More tools menu | - | estable | `leer` | No |

### Multimedia (17)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `multimedia.insertar_imagen` | Insertar imagen (PNG/JPG/GIF/SVG/WEBP/TIFF)... | Insert image | - | estable | `editar_contenido` | No |
| `multimedia.insert_link_card` | Insertar tarjeta de enlace web o salto interno... | Insert link card | - | estable | `editar_contenido` | No |
| `multimedia.insert_gif` | Insertar GIF animado en el lienzo... | Insert gif | - | estable | `editar_contenido` | No |
| `multimedia.insert_html_embed` | Insertar bloque HTML / CSS / JS animado... | Insert html embed | - | estable | `editar_contenido` | No |
| `multimedia.media_play_pause` | Reproducir / Pausar video o GIF seleccionado | Media play pause | - | estable | `editar_contenido` | No |
| `multimedia.html_freeze_resume` | Activar / Congelar bloque HTML (0% GPU) | Html freeze resume | - | estable | `editar_contenido` | No |
| `multimedia.media_capture_frame` | Capturar fotograma actual de video al lienzo | Media capture frame | - | estable | `editar_contenido` | No |
| `ia.gemini_enviar_enlace` | Enviar enlace web o YouTube seleccionado a Gemini Notebook... | Send link to Gemini Notebook | - | estable | `red_e_ia` | Sí |
| `multimedia.textbox_url_to_linkcard` | Convertir enlace de texto en tarjeta interactiva | Textbox url to linkcard | - | estable | `editar_contenido` | No |
| `youtube.abrir` | Abrir video en visor nativo de YouTube | Open video in native YouTube viewer | - | estable | `red_e_ia` | No |
| `youtube.reproducir_pausar` | Reproducir o pausar video de YouTube | Play or pause YouTube video | - | estable | `editar_contenido` | No |
| `youtube.ir_a_tiempo` | Saltar a un segundo exacto del video | Seek YouTube video timestamp | - | estable | `leer` | No |
| `youtube.calidad` | Configurar calidad, códec o solo audio | Configure YouTube quality or audio-only | - | estable | `cambiar_ajustes` | No |
| `youtube.velocidad` | Ajustar velocidad de YouTube sin cambiar tono | Set YouTube pitch-preserving speed | - | estable | `cambiar_ajustes` | No |
| `youtube.bucle_ab` | Definir bucle A-B en video de estudio | Configure YouTube A-B study loop | - | estable | `cambiar_ajustes` | No |
| `youtube.capturar_fotograma` | Capturar fotograma de YouTube al lienzo | Capture YouTube frame to canvas | - | estable | `editar_contenido` | No |
| `youtube.buscar_transcripcion` | Buscar texto en subtítulos y transcripción | Search YouTube captions and transcript | - | estable | `leer` | No |

### Objetos (37)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `objeto.group_objects` | Group objects | Group objects | - | estable | `editar_contenido` | No |
| `objeto.ungroup_objects` | Ungroup objects | Ungroup objects | - | estable | `editar_contenido` | No |
| `objeto.duplicate_objects` | Duplicate objects | Duplicate objects | - | estable | `editar_contenido` | No |
| `objeto.clipboard_paste` | Clipboard paste | Clipboard paste | - | estable | `editar_contenido` | No |
| `objeto.add_redaction` | Add redaction | Add redaction | - | estable | `editar_contenido` | No |
| `objeto.add_connector` | Add connector | Add connector | - | estable | `editar_contenido` | No |
| `objeto.img_enhance_whiteboard` | Img enhance whiteboard | Img enhance whiteboard | - | estable | `editar_contenido` | No |
| `objeto.img_remove_bg` | Img remove bg | Img remove bg | - | estable | `editar_contenido` | No |
| `objeto.img_rotate_90` | Img rotate 90 | Img rotate 90 | - | estable | `editar_contenido` | No |
| `objeto.img_toggle_opacity` | Img toggle opacity | Img toggle opacity | - | estable | `editar_contenido` | No |
| `objeto.img_crop` | Img crop | Img crop | - | estable | `editar_contenido` | No |
| `objeto.sticker_opamp` | Sticker opamp | Sticker opamp | - | estable | `editar_contenido` | No |
| `objeto.sticker_resistor` | Sticker resistor | Sticker resistor | - | estable | `editar_contenido` | No |
| `objeto.sticker_axes` | Sticker axes | Sticker axes | - | estable | `editar_contenido` | No |
| `objeto.sticker_note` | Sticker note | Sticker note | - | estable | `editar_contenido` | No |
| `objeto.text_bold` | Text bold | Text bold | - | estable | `editar_contenido` | No |
| `objeto.text_italic` | Text italic | Text italic | - | estable | `editar_contenido` | No |
| `objeto.text_underline` | Text underline | Text underline | - | estable | `editar_contenido` | No |
| `objeto.text_bullet_list` | Text bullet list | Text bullet list | - | estable | `editar_contenido` | No |
| `objeto.text_checkbox_toggle` | Text checkbox toggle | Text checkbox toggle | - | estable | `editar_contenido` | No |
| `objeto.toggle_lock_in_place` | Toggle lock in place | Toggle lock in place | - | estable | `editar_contenido` | Sí |
| `objeto.search_in_this_sheet` | Search in this sheet | Search in this sheet | - | estable | `editar_contenido` | No |
| `objeto.clipboard_copy` | Clipboard copy | Clipboard copy | - | estable | `editar_contenido` | No |
| `objeto.clipboard_cut` | Clipboard cut | Clipboard cut | - | estable | `editar_contenido` | No |
| `objeto.adjust_sheet_spacing` | Adjust sheet spacing | Adjust sheet spacing | - | estable | `editar_contenido` | No |
| `objeto.insert_vertical_space` | Insert vertical space | Insert vertical space | - | estable | `editar_contenido` | No |
| `objeto.edit_sheet_content` | Edit sheet content | Edit sheet content | - | estable | `editar_contenido` | No |
| `objeto.snip_region_as_image` | Snip region as image | Snip region as image | - | estable | `editar_contenido` | No |
| `objeto.agregar_texto` | Insertar caja de texto | Add text box | - | estable | `editar_contenido` | No |
| `objeto.agregar_forma` | Insertar figura geométrica | Add geometric shape | - | estable | `editar_contenido` | No |
| `objeto.mover` | Mover objeto | Move object | - | estable | `editar_contenido` | No |
| `objeto.eliminar` | Eliminar objeto | Delete object | - | estable | `editar_contenido` | Sí |
| `imagen.transformar` | Mover, redimensionar o rotar imagen | Move, resize or rotate image | - | estable | `editar_contenido` | No |
| `imagen.recortar` | Recortar imagen sin perder el original | Non-destructive image crop | - | estable | `editar_contenido` | No |
| `imagen.enderezar_pizarra` | Enderezar perspectiva de foto de pizarra | Rectify whiteboard perspective | - | estable | `editar_contenido` | No |
| `imagen.filtrar_pizarra` | Limpiar luz y contraste de pizarra | Enhance whiteboard lighting | - | estable | `editar_contenido` | No |
| `imagen.fijar_fondo` | Fijar o soltar imagen como fondo | Lock or unlock photo as background | - | estable | `editar_contenido` | No |

### Paginas (9)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `pagina.agregar` | Add page | Add page | - | estable | `editar_contenido` | No |
| `pagina.rotar` | Rotate page 90 degrees | Rotate page 90 degrees | - | estable | `editar_contenido` | No |
| `pagina.eliminar` | Delete current page | Delete current page | - | estable | `editar_contenido` | Sí |
| `pagina.anterior` | Go to previous page | Go to previous page | - | estable | `leer` | No |
| `pagina.siguiente` | Go to next page | Go to next page | - | estable | `leer` | No |
| `pagina.duplicar` | Duplicar página actual | Duplicate active page | - | estable | `editar_contenido` | No |
| `pagina.reordenar` | Reordenar página | Reorder page | - | estable | `editar_contenido` | No |
| `pagina.configurar_geometria` | Configurar tamaño y límites de hoja | Configure page geometry and limits | - | estable | `editar_contenido` | No |
| `pagina.orientacion` | Cambiar orientación de la hoja | Switch page orientation | - | estable | `editar_contenido` | No |

### Papel (7)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `papel.siguiente` | Cycle paper template | Cycle paper template | - | estable | `editar_contenido` | No |
| `papel.isometric` | Papel isométrico 30° | Paper isometric | - | estable | `editar_contenido` | No |
| `papel.loglog` | Papel logarítmico Log-Log | Paper loglog | - | estable | `editar_contenido` | No |
| `papel.polar` | Papel de coordenadas polares | Paper polar | - | estable | `editar_contenido` | No |
| `papel.smith` | Plantilla Carta de Smith (RF) | Paper smith | - | estable | `editar_contenido` | No |
| `papel.cornell` | Plantilla de apuntes Cornell | Paper cornell | - | estable | `editar_contenido` | No |
| `papel.music` | Plantilla pentagrama musical | Paper music | - | estable | `editar_contenido` | No |

### Presentación (2)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `vista.presenter_mode` | Alternar Modo Presentador + Puntero Láser | Presenter mode | - | estable | `cambiar_ajustes` | No |
| `vista.open_projector` | Abrir ventana de proyector (segundo monitor) | Open projector | - | estable | `cambiar_ajustes` | No |

### Rendimiento (3)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `vista.toggle_gpu_accel` | Alternar modo Ultra Eficiente (0% GPU) / Acelerado | Toggle gpu accel | - | estable | `cambiar_ajustes` | No |
| `multimedia.media_trim_memory` | Liberar cachés y compactar RAM ahora | Media trim memory | - | estable | `editar_contenido` | No |
| `trabajos.cancelar` | Cancelar trabajo en segundo plano | Cancel background job | - | estable | `editar_contenido` | No |

### STEM (39)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `stem.add_formula` | Insertar bloque matemático 2D | Add formula | `Ctrl+M` | estable | `editar_contenido` | No |
| `stem.check_step` | Verificar paso algebraico... | Check step | - | estable | `editar_contenido` | No |
| `stem.add_circuit` | Resolver circuito MNA (DC / AC / Diodos)... | Add circuit | - | estable | `editar_contenido` | No |
| `stem.add_kmap` | Simplificar Mapa de Karnaugh... | Add kmap | - | estable | `editar_contenido` | No |
| `stem.add_plot` | Add plot | Add plot | - | estable | `editar_contenido` | No |
| `stem.add_calc_card` | Insertar tarjeta interactiva CASIO... | Add calc card | - | estable | `editar_contenido` | No |
| `stem.add_plot_3d` | Insertar superficie 3D z = f(x,y) rotable... | Add plot 3d | - | estable | `editar_contenido` | No |
| `stem.add_matrix_sel` | Resolver matriz / sistema lineal (SEL)... | Add matrix sel | - | estable | `editar_contenido` | No |
| `stem.add_transient_laplace` | Simulación transitoria + Laplace (s)... | Add transient laplace | - | estable | `editar_contenido` | No |
| `stem.cycle_math_submode` | Cycle math submode | Cycle math submode | - | estable | `editar_contenido` | No |
| `stem.param_slider` | Insertar deslizador de parámetro reactivo... | Param slider | - | estable | `editar_contenido` | No |
| `stem.ocr_confirm_formula` | OCR a fórmula 2D con confirmación... | Ocr confirm formula | - | estable | `editar_contenido` | No |
| `exportar.lab_html` | Exportar memoria de cálculo / informe Lab (.html)... | Export lab html | - | estable | `exportar_y_compartir` | No |
| `stem.casio_reverse_keys` | Traducir ecuación a teclas CASIO... | Casio reverse keys | - | estable | `editar_contenido` | No |
| `stem.add_phasor_diag` | Diagrama fasorial vectorial (Rect/Polar/Exp)... | Add phasor diag | - | estable | `editar_contenido` | No |
| `stem.add_bode_plot` | Diagrama de Bode semilogarítmico |H(jw)|... | Add bode plot | - | estable | `editar_contenido` | No |
| `stem.var_inspector` | Inspector de variables y dimensiones SI... | Var inspector | - | estable | `editar_contenido` | No |
| `stem.add_code_block` | Add code block | Add code block | - | estable | `editar_contenido` | Sí |
| `stem.adv_math` | Laboratorio Matemático (Eigen / EDO / Cálculo)... | Adv math | - | estable | `editar_contenido` | No |
| `stem.compare_4_casio` | Comparador de 4 modelos CASIO... | Compare 4 casio | - | estable | `editar_contenido` | No |
| `stem.recognize_circuit` | Reconocer circuito a mano alzada... | Recognize circuit | - | estable | `editar_contenido` | No |
| `stem.eng_toolbox` | Eng toolbox | Eng toolbox | - | estable | `editar_contenido` | No |
| `stem.formula_ast_search` | Búsqueda semántica de fórmulas (AST)... | Formula ast search | - | estable | `editar_contenido` | No |
| `stem.control_block_lab` | Diagrama de bloques de control (PID / Routh)... | Control block lab | - | estable | `editar_contenido` | Sí |
| `stem.circuit_topo_audit` | Circuit topo audit | Circuit topo audit | - | estable | `editar_contenido` | No |
| `stem.reactive_math_eval` | Evaluar ecuaciones reactivas (=) y variables | Reactive math eval | - | estable | `editar_contenido` | No |
| `stem.chemistry_balancer` | Reconocer y balancear ecuación química 2D... | Chemistry balancer | - | estable | `editar_contenido` | No |
| `calculadora.mostrar` | Mostrar panel rápido de calculadora | Show quick calculator panel | `Alt+C` | estable | `cambiar_ajustes` | No |
| `calculadora.ocultar` | Ocultar panel rápido de calculadora | Hide quick calculator panel | - | estable | `cambiar_ajustes` | No |
| `calculadora.alternar` | Mostrar u ocultar calculadora rápida | Toggle quick calculator | `Alt+C` | estable | `cambiar_ajustes` | No |
| `calculadora.elegir_modelo` | Elegir modelo de calculadora Casio | Select Casio calculator model | - | estable | `cambiar_ajustes` | No |
| `calculadora.modo_panel` | Cambiar modo acoplado, flotante o tarjeta | Switch calculator panel mode | - | estable | `cambiar_ajustes` | No |
| `calculadora.pulsar_tecla` | Pulsar tecla física en calculadora | Press physical calculator key | - | estable | `editar_contenido` | No |
| `calculadora.ejecutar_secuencia` | Ejecutar secuencia de teclas o expresión | Execute calculator key sequence or expression | - | estable | `editar_contenido` | No |
| `calculadora.pegar_en_pagina` | Pegar resultado o secuencia de calculadora al lienzo | Paste calculator result or key sequence to page | - | estable | `editar_contenido` | No |
| `escena3d.abrir_fisica` | Insertar escena física 3D interactiva | Insert interactive 3D physics scene | - | estable | `editar_contenido` | No |
| `escena3d.camara` | Cambiar vista de cámara 3D o corte | Switch 3D camera preset or section cut | - | estable | `cambiar_ajustes` | No |
| `escena3d.graficar_superficie` | Graficar superficie matemática 3D nativa | Plot native 3D mathematical surface | - | estable | `editar_contenido` | No |
| `stem.verificar_unidades` | Evaluar expresión con análisis dimensional SI | Evaluate SI dimensional engineering expression | - | estable | `leer` | No |

### Seguridad (4)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `seguridad.guardar_cifrado` | Guardar cuaderno cifrado (AES-256-GCM)... | Save AES-256-GCM encrypted notebook | - | estable | `cuenta_y_seguridad` | Sí |
| `seguridad.abrir_cifrado` | Abrir cuaderno cifrado (AES-256-GCM)... | Open encrypted notebook | - | estable | `cuenta_y_seguridad` | No |
| `seguridad.modo_examen` | Activar / Desbloquear Modo Examen con PIN... | Toggle exam PIN lock | - | estable | `cuenta_y_seguridad` | Sí |
| `seguridad.bloquear_nota` | Lock or unlock note with passphrase | Lock or unlock note with passphrase | - | estable | `cuenta_y_seguridad` | Sí |

### Sincronización (4)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `cuaderno.folder_sync_3modes` | Sincronizar biblioteca (Subir/Reemplazar/Fusionar)... | Folder sync 3modes | - | estable | `organizar_biblioteca` | No |
| `cuaderno.backup_restore_mgr` | Respaldar o restaurar biblioteca / nota individual... | Backup restore mgr | - | estable | `organizar_biblioteca` | No |
| `estudio.auto_sync_watcher` | Configurar auto-sincronización cifrada por carpeta... | Auto sync watcher | - | estable | `editar_contenido` | No |
| `sync.fusionar_crdt` | Fusionar operaciones de sincronización sin pérdida | Merge lossless CRDT sync operations | - | estable | `editar_contenido` | No |

### Tinta (42)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `tinta.herramienta.mano` | Select Hand pan tool | Select Hand pan tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.lapiz` | Select Pen tool | Select Pen tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.resaltador` | Select Highlighter tool | Select Highlighter tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.borrador` | Select Eraser tool | Select Eraser tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.lazo` | Select Lasso tool | Select Lasso tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.laser` | Select Laser pointer tool | Select Laser pointer tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.rectangulo` | Select Rectangle shape tool | Select Rectangle shape tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.flecha` | Select Arrow shape tool | Select Arrow shape tool | - | estable | `cambiar_ajustes` | No |
| `tinta.herramienta.recorte` | Select Page crop tool | Select Page crop tool | - | estable | `cambiar_ajustes` | No |
| `tinta.formas_al_mantener` | Formas al mantener el lápiz quieto (activar o desactivar) | Toggle hold-to-snap shapes | - | estable | `cambiar_ajustes` | No |
| `tinta.color.negro` | Set ink color black | Set ink color black | - | estable | `cambiar_ajustes` | No |
| `tinta.color.azul` | Set ink color blue | Set ink color blue | - | estable | `cambiar_ajustes` | No |
| `tinta.color.rojo` | Set ink color red | Set ink color red | - | estable | `cambiar_ajustes` | No |
| `tinta.color.verde` | Set ink color green | Set ink color green | - | estable | `cambiar_ajustes` | No |
| `tinta.color.amarillo` | Set ink color yellow | Set ink color yellow | - | estable | `cambiar_ajustes` | No |
| `tinta.toggle_stab` | Toggle stab | Toggle stab | - | estable | `cambiar_ajustes` | No |
| `tinta.cycle_eraser_filter` | Cycle eraser filter | Cycle eraser filter | - | estable | `cambiar_ajustes` | No |
| `tinta.limpiar_resaltados` | Clear all highlights | Clear all highlights | - | estable | `editar_contenido` | Sí |
| `tinta.toggle_partial_eraser` | Toggle partial eraser | Toggle partial eraser | - | estable | `cambiar_ajustes` | No |
| `general.cycle_pen_style` | Cambiar estilo de lápiz (Bolígrafo/Pluma/Pincel/Lápiz) | Cycle pen style | - | estable | `editar_contenido` | No |
| `tinta.copy_stroke_style` | Copy stroke style | Copy stroke style | - | estable | `cambiar_ajustes` | No |
| `tinta.restyle_ink` | Restyle ink | Restyle ink | - | estable | `editar_contenido` | No |
| `tinta.htr_to_text` | Convertir escritura manuscrita a texto editable (HTR) | Htr to text | - | estable | `editar_contenido` | No |
| `tinta.htr_to_math` | Convertir escritura manuscrita a ecuación 2D | Htr to math | - | estable | `editar_contenido` | No |
| `tinta.pen_width_fine` | Pen width fine | Pen width fine | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_width_med` | Pen width med | Pen width med | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_width_bold` | Pen width bold | Pen width bold | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_width_marker` | Pen width marker | Pen width marker | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_opacity_100` | Pen opacity 100 | Pen opacity 100 | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_opacity_75` | Pen opacity 75 | Pen opacity 75 | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_opacity_50` | Pen opacity 50 | Pen opacity 50 | - | estable | `cambiar_ajustes` | No |
| `tinta.pen_opacity_30` | Pen opacity 30 | Pen opacity 30 | - | estable | `cambiar_ajustes` | No |
| `tinta.handwriting_reflow` | Reflujo responsivo de escritura manuscrita | Handwriting reflow | - | estable | `editar_contenido` | No |
| `tinta.paste_as_handwriting` | Pegar texto transformado a escritura manuscrita... | Paste as handwriting | - | estable | `editar_contenido` | No |
| `tinta.handwriting_spelling` | Handwriting spelling | Handwriting spelling | - | experimental | `editar_contenido` | No |
| `tinta.zoom_writing_box` | Alternar Caja de Zoom para Escritura (auto-avance) | Zoom writing box | - | estable | `cambiar_ajustes` | No |
| `tinta.stylus_double_tap_eraser` | Alternar lápiz / borrador (doble toque) | Stylus double tap eraser | - | estable | `cambiar_ajustes` | No |
| `tinta.ink_word_space_gesture` | Insertar espacio o unir palabras manuscritas | Ink word space gesture | - | estable | `editar_contenido` | No |
| `tinta.tachar_para_borrar` | Tachar para borrar, solo tinta (activar o desactivar) | Toggle scribble-to-erase | - | estable | `cambiar_ajustes` | No |
| `tinta.trazar` | Trazar línea de tinta vectorial | Draw vector ink stroke | - | estable | `editar_contenido` | No |
| `tinta.lazo.recolorear` | Recolorear selección de lazo | Recolor lasso selection | - | estable | `editar_contenido` | No |
| `tinta.anclar_objeto` | Anclar trazo de tinta a una imagen u objeto | Anchor ink stroke to object | - | estable | `editar_contenido` | No |

### Vista (23)

| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | Ámbito | Confirmación |
|---|---|---|---|---|---|---|
| `vista.modo_pdf` | Switch to Paginated PDF mode | Switch to Paginated PDF mode | - | estable | `cambiar_ajustes` | No |
| `vista.modo_lienzo` | Switch to Infinite Canvas mode | Switch to Infinite Canvas mode | - | estable | `cambiar_ajustes` | No |
| `vista.zoom_alejar` | Zoom out | Zoom out | - | estable | `leer` | No |
| `vista.zoom_restablecer` | Reset zoom to 100% | Reset zoom to 100% | - | estable | `leer` | No |
| `vista.zoom_acercar` | Zoom in | Zoom in | - | estable | `leer` | No |
| `busqueda.siguiente` | Find next text match | Find next text match | - | estable | `leer` | No |
| `vista.toggle_minimap` | Mostrar / Ocultar minimapa espacial | Toggle minimap | - | estable | `cambiar_ajustes` | No |
| `vista.focus_mode` | Alternar Modo Concentración (sin distracciones) | Focus mode | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_sidebar` | Toggle sidebar | Toggle sidebar | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_inspector` | Toggle inspector | Toggle inspector | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_academic` | Toggle academic | Toggle academic | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_search` | Toggle search | Toggle search | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_appearance` | Toggle appearance | Toggle appearance | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_spread` | Alternar Vista Doble Página (libro) | Toggle spread | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_split_view` | Alternar Vista Dividida Horizontal (lado a lado) | Toggle split view | - | estable | `cambiar_ajustes` | No |
| `vista.freeze_projector` | Freeze projector | Freeze projector | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_snap_grid` | Toggle snap grid | Toggle snap grid | - | estable | `cambiar_ajustes` | No |
| `vista.command_palette` | Command palette | Command palette | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_reading_view` | Alternar Vista de Lectura / Edición | Toggle reading view | - | estable | `cambiar_ajustes` | No |
| `vista.theme_selector` | Seleccionar tema visual... | Theme selector | - | estable | `cambiar_ajustes` | No |
| `vista.toolbar_orientation` | Cambiar orientación de barra de herramientas | Toolbar orientation | - | estable | `cambiar_ajustes` | No |
| `vista.edit_custom_css` | Editar fragmento CSS personalizado... | Edit custom css | - | estable | `cambiar_ajustes` | No |
| `vista.toggle_split_vertical` | Alternar Vista Dividida Vertical (arriba / abajo) | Toggle split vertical | - | estable | `cambiar_ajustes` | No |

## Ajustes y Personalizaciones (`RegistroAjustes`)

| Clave | Nombre (ES) | Tipo | Alcance | Ámbito | Confirmación |
|---|---|---|---|---|---|
| `apariencia.tema` | Tema visual | `enum` | `aplicacion` | `cambiar_ajustes` | No |
| `apariencia.opacidad_vidrio` | Opacidad del material translúcido | `number` | `aplicacion` | `cambiar_ajustes` | No |
| `apariencia.reducir_transparencia` | Reducir transparencia | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `apariencia.aumentar_contraste` | Aumentar contraste | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `apariencia.reducir_movimiento` | Reducir movimiento | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `apariencia.css_personalizado` | Hoja de estilo personalizada | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `barra.orientacion` | Orientación de barra | `enum` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.barra_lateral` | Barra lateral visible | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.inspector` | Inspector visible | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.pestana_inspector` | Pestaña activa del inspector | `integer` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.minimapa` | Minimapa de lienzo | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.modo_concentracion` | Modo concentración | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `interfaz.mostrar_experimentales` | Mostrar funciones experimentales | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `tinta.herramienta` | Herramienta activa | `enum` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.estilo` | Estilo de pluma | `enum` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.color` | Color de tinta | `color_hex` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.grosor` | Grosor de trazo | `number` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.opacidad` | Opacidad de tinta | `number` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.estabilizacion` | Estabilización de trazo | `number` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.formas_al_mantener` | Formas al mantener quieto | `boolean` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.tachar_para_borrar` | Tachar para borrar | `boolean` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.ajustar_cuadricula` | Ajustar a cuadrícula | `boolean` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.borrador_parcial` | Borrador de precisión | `boolean` | `herramienta` | `cambiar_ajustes` | No |
| `tinta.filtro_borrador` | Filtro del borrador | `enum` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.0.color` | Color pluma favorita 1 | `color_hex` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.0.grosor` | Grosor pluma favorita 1 | `number` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.1.color` | Color pluma favorita 2 | `color_hex` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.1.grosor` | Grosor pluma favorita 2 | `number` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.2.color` | Color pluma favorita 3 | `color_hex` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.2.grosor` | Grosor pluma favorita 3 | `number` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.3.color` | Color pluma favorita 4 | `color_hex` | `herramienta` | `cambiar_ajustes` | No |
| `pluma.favoritas.3.grosor` | Grosor pluma favorita 4 | `number` | `herramienta` | `cambiar_ajustes` | No |
| `documento.doble_pagina` | Vista doble página | `boolean` | `cuaderno` | `cambiar_ajustes` | No |
| `pagina.patron_papel` | Plantilla de papel | `enum` | `pagina` | `editar_contenido` | No |
| `pdf.direccion_desplazamiento` | Dirección de desplazamiento PDF | `enum` | `cuaderno` | `cambiar_ajustes` | No |
| `accesibilidad.regla_lectura` | Regla de lectura enfocada | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.altura_regla_px` | Altura de regla de lectura | `integer` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.modo_dislexia` | Modo lectura amigable (dislexia) | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.tinte_papel` | Tinte de papel anti-fatiga | `enum` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.daltonismo` | Paleta para daltonismo | `enum` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.escala_texto_pct` | Escala de texto (%) | `integer` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.tts_velocidad` | Velocidad de lectura en voz alta | `integer` | `aplicacion` | `cambiar_ajustes` | No |
| `accesibilidad.tts_volumen` | Volumen de lectura en voz alta | `integer` | `aplicacion` | `cambiar_ajustes` | No |
| `rendimiento.aceleracion_gpu` | Aceleración por GPU | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `privacidad.ia.sin_conexion` | Modo IA solo local | `boolean` | `aplicacion` | `cuenta_y_seguridad` | Sí |
| `ia.modelo_local` | Modelo LLM local | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `audio.ruta_whisper_modelo` | Ruta de modelo Whisper | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `sincronizacion.auto_activa` | Auto-sincronización de carpeta | `boolean` | `aplicacion` | `cambiar_ajustes` | No |
| `sincronizacion.carpeta` | Carpeta de sincronización | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `sincronizacion.cifrada` | Sincronización cifrada | `boolean` | `aplicacion` | `cuenta_y_seguridad` | Sí |
| `atajos.academic.horarios` | Atajo: academic.horarios | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.academic.tec_digital` | Atajo: academic.tec_digital | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.edit.delete` | Atajo: edit.delete | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.edit.find` | Atajo: edit.find | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.edit.redo` | Atajo: edit.redo | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.edit.undo` | Atajo: edit.undo | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.file.export_pdf` | Atajo: file.export_pdf | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.file.open` | Atajo: file.open | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.file.print` | Atajo: file.print | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.file.save` | Atajo: file.save | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.stem.check_my_work` | Atajo: stem.check_my_work | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.stem.circuit_block` | Atajo: stem.circuit_block | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.stem.math_block` | Atajo: stem.math_block | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.stem.plot_block` | Atajo: stem.plot_block | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.study.audio_record` | Atajo: study.audio_record | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.study.flashcards` | Atajo: study.flashcards | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.eraser` | Atajo: tool.eraser | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.hand` | Atajo: tool.hand | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.highlighter` | Atajo: tool.highlighter | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.laser` | Atajo: tool.laser | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.lasso` | Atajo: tool.lasso | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.pen` | Atajo: tool.pen | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.shape_arrow` | Atajo: tool.shape_arrow | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.shape_rect` | Atajo: tool.shape_rect | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.tool.textbox` | Atajo: tool.textbox | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.view.command_palette` | Atajo: view.command_palette | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.view.focus_mode` | Atajo: view.focus_mode | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.view.zoom_fit` | Atajo: view.zoom_fit | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.view.zoom_in` | Atajo: view.zoom_in | `string` | `aplicacion` | `cambiar_ajustes` | No |
| `atajos.view.zoom_out` | Atajo: view.zoom_out | `string` | `aplicacion` | `cambiar_ajustes` | No |

## Superficies y Menús (`RegistroInterfaz`)

- **`barra.principal`** (Barra principal): 34 elementos de primer nivel.
- **`menu.archivo`** (Archivo): 15 elementos de primer nivel.
- **`menu.interop`** (Interoperabilidad): 5 elementos de primer nivel.
- **`menu.stem`** (STEM): 29 elementos de primer nivel.
- **`menu.estudio`** (Estudio): 35 elementos de primer nivel.
- **`menu.mas`** (Más herramientas): 27 elementos de primer nivel.
- **`menu.contextual_lienzo`** (Menú contextual del lienzo): 11 elementos de primer nivel.
- **`panel.apariencia`** (Panel de Apariencia): 5 elementos de primer nivel.

### Diálogos Automatizables

- **`dialogo.exportar_pdf`** (Exportar PDF) -> confirma con `archivo.exportar_pdf` (2 campos).
- **`dialogo.formula`** (Insertar fórmula matemática) -> confirma con `stem.add_formula` (2 campos).
- **`dialogo.circuito`** (Resolver circuito MNA) -> confirma con `stem.add_circuit` (2 campos).
- **`dialogo.grafica_2d`** (Insertar gráfica 2D) -> confirma con `stem.add_plot` (3 campos).
- **`dialogo.capa_nueva`** (Nueva capa) -> confirma con `capas.add` (1 campos).
- **`dialogo.titulo_documento`** (Renombrar cuaderno) -> confirma con `documento.titulo` (1 campos).
- **`dialogo.bloqueo_nota`** (Bloquear o desbloquear nota) -> confirma con `seguridad.bloquear_nota` (1 campos).

