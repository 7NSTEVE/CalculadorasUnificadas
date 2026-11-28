# Matriz de seguimiento de 987 requisitos de CuadernU

> **Fuente canónica en el repositorio:** [`matriz_987.csv`](matriz_987.csv)
> **Fecha de reclasificación:** 28-nov-2026 (Fase 0 del Plan Maestro).
> **Nota:** Las descripciones extensas y capturas de investigación permanecen en `private_local/` (ignorado por Git). Este archivo contiene únicamente los IDs, estados honestos, fases, criterios medibles y nombres de pruebas.

## Reglas estrictas de estado

1. Una fila solo pasa a **`Implementado completamente`** cuando se cumplen las dos cosas:
   - existe al menos una **prueba automática**, declarada en la columna `prueba`, que la ejecuta y pasa en `ctest`;
   - hay **capturas de pantalla de la app real** que muestran la función funcionando, enlazadas en `evidencia_pruebas` (regla 10 de `AGENTS.md`).
   Sin capturas, la fila se queda en `A medias` aunque el código y la prueba existan.
2. Una fila solo pasa a **`Verificado por otro agente`** cuando un revisor distinto (`revisor_independiente != responsable_implementacion`) revisa las capturas y reproduce la prueba sobre el mismo commit, y registra evidencia y fecha.
3. Capturas aceptadas:
   - Windows: `build/studio-x64/capturas/<id>/*.png`.
   - iPad: el enlace a la corrida de GitHub Actions que guarda las capturas del simulador (`https://github.com/.../actions/runs/<n>`).
4. `tools/check_workspace_hygiene.py` rechaza cualquier commit cuya matriz marque una fila como implementada o verificada sin esas capturas.
5. `MatrixCsvFormatTest` valida únicamente la integridad estructural y las reglas del CSV; **no** ejecuta las 987 funciones.

## Resumen tras el cierre de Fases 0–6, retiro de WebView2 y cierre profundo (28-nov-2026)

- **Reclasificadas de `Bloqueado` / `No aplica` → `Pendiente` por alcance total aprobado:** 80
- **Mantenidas en `No aplica` (restricciones comerciales de terceros, Android congelado, editor web):** 42
- **Bloqueadas en CSV:** 0 (las validaciones que requieren hardware físico iPad/macOS o credenciales externas en la nube permanecen en `A medias` o `Pendiente` sin promoverse artificialmente).
- **Marcadas antes como `Implementado completamente` con prueba automática:** 200 (Fase 0 `11` + Fase 1 `7` + Fase 2 `20` + Fases 3–6 `101` + cierre profundo y cero WebView2 `61`).
- **Bajadas a `A medias` el 28-nov-2026 por la regla 10:** las 200. Ninguna tenía capturas de la app real que la mostraran funcionando. Las 3 filas de «app de Windows» solo tenían capturas del 26-nov, de la versión anterior a las Fases 1–6. Cada fila lo explica en `notas`, y su prueba automática sigue declarada en `prueba`.

| Estado | Filas |
|---|---:|
| Implementado completamente | 0 |
| A medias | 809 |
| Pendiente | 136 |
| Bloqueado | 0 |
| No aplica | 42 |
| **Total** | **987** |

## Desglose por dominio

| Dominio | Total | Implementado | A medias | Pendiente | No aplica |
|---|---:|---:|---:|---:|---:|
| ORG | 144 | 0 | 123 | 21 | 0 |
| INK | 119 | 0 | 113 | 3 | 3 |
| EDIT | 127 | 0 | 122 | 4 | 1 |
| PDF | 90 | 0 | 86 | 4 | 0 |
| MATH | 34 | 0 | 23 | 10 | 1 |
| AUD | 60 | 0 | 50 | 8 | 2 |
| LINK | 22 | 0 | 22 | 0 | 0 |
| AI | 65 | 0 | 39 | 18 | 8 |
| COL | 40 | 0 | 18 | 19 | 3 |
| SYNC | 73 | 0 | 40 | 26 | 7 |
| EXT | 85 | 0 | 65 | 17 | 3 |
| UI | 87 | 0 | 67 | 6 | 14 |
| DATA | 41 | 0 | 41 | 0 | 0 |

## Distribución por fase del plan

| Fase | Filas |
|---|---:|
| Fase 1 | 52 |
| Fase 2 | 127 |
| Fase 3.1 | 84 |
| Fase 3.10 | 90 |
| Fase 3.11 | 29 |
| Fase 3.12 | 47 |
| Fase 3.14 | 1 |
| Fase 3.2 | 95 |
| Fase 3.3 | 39 |
| Fase 3.4 | 26 |
| Fase 3.5 | 106 |
| Fase 3.6 | 53 |
| Fase 3.7 | 21 |
| Fase 3.8 | 50 |
| Fase 3.9 | 33 |
| Fase 4.2 | 1 |
| Fase 4.3 | 12 |
| Fase 4.8 | 2 |
| Fase 5 | 57 |
| Fase 6 | 20 |
| No aplica | 42 |

## Validación del formato

```powershell
& "D:\DevTools\CMake\bin\ctest.exe" --test-dir build/studio-x64 -C Release -R MatrixCsvFormatTest --output-on-failure
```
