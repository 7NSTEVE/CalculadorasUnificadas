# Matriz de seguimiento de 987 requisitos de CuadernU

> **Fuente canónica en el repositorio:** [`matriz_987.csv`](matriz_987.csv)
> **Fecha de reclasificación:** 28-nov-2026 (Fase 0 del Plan Maestro).
> **Nota:** Las descripciones extensas y capturas de investigación permanecen en `private_local/` (ignorado por Git). Este archivo contiene únicamente los IDs, estados honestos, fases, criterios medibles y nombres de pruebas.

## Reglas estrictas de estado

1. Una fila solo pasa a **`Implementado completamente`** cuando existe al menos una **prueba automática** declarada en la columna `prueba` que la ejecuta y pasa en `ctest`.
2. Una fila solo pasa a **`Verificado por otro agente`** cuando un revisor distinto (`revisor_independiente != responsable_implementacion`) reproduce la prueba sobre el mismo commit y registra evidencia y fecha.
3. `MatrixCsvFormatTest` valida únicamente la integridad estructural y las reglas del CSV; **no** ejecuta las 987 funciones.

## Resumen tras el cierre de Fases 0–6 (28-nov-2026)

- **Reclasificadas de `Bloqueado` / `No aplica` → `Pendiente` por alcance total aprobado:** 80
- **Mantenidas en `No aplica` (restricciones comerciales de terceros, Android congelado, editor web):** 42
- **Bloqueadas en CSV:** 0 (las validaciones que requieren hardware físico iPad/macOS o credenciales externas en la nube permanecen en `A medias` o `Pendiente` sin promoverse artificialmente).
- **Promovidas a `Implementado completamente` con prueba automática en verde:** Fase 0 (`11`) + Fase 1 (`+7`) + Fase 2 (`+20`) + Fases 3–6 (`+101`: pizarra/geometría infinita `3.2-bis`, ingesta académica `3.15`, YouTube nativo + WSOLA `3.16`, IA creadora y agente autónomo `3.8-bis`/`3.8-ter`, CRDT/E2EE/nube Cloudflare `3.10`, redacción PDF `3.4`, plantillas/HME/wikilinks/plugins, panel rápido 4-Casio `4.1-bis`, motor dimensional/STEM/reactivo, Vitral 3D PBR 14 familias/88 variantes, Vitral UI Kit + Windows UIA `364/364`, puente C ABI FFI Windows↔iPad).

| Estado | Filas |
|---|---:|
| Implementado completamente | 139 |
| A medias | 664 |
| Pendiente | 142 |
| Bloqueado | 0 |
| No aplica | 42 |
| **Total** | **987** |

## Desglose por dominio

| Dominio | Total | Implementado | A medias | Pendiente | No aplica |
|---|---:|---:|---:|---:|---:|
| ORG | 144 | 19 | 104 | 21 | 0 |
| INK | 119 | 11 | 102 | 3 | 3 |
| EDIT | 127 | 18 | 104 | 4 | 1 |
| PDF | 90 | 9 | 72 | 9 | 0 |
| MATH | 34 | 21 | 2 | 10 | 1 |
| AUD | 60 | 9 | 41 | 8 | 2 |
| LINK | 22 | 6 | 16 | 0 | 0 |
| AI | 65 | 8 | 31 | 18 | 8 |
| COL | 40 | 8 | 10 | 19 | 3 |
| SYNC | 73 | 10 | 30 | 26 | 7 |
| EXT | 85 | 7 | 57 | 18 | 3 |
| UI | 87 | 13 | 54 | 6 | 14 |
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
