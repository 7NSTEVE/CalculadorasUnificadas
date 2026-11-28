# <ID de la fila> — <nombre de la función>

Ficha de verificación (reglas 10, 11 y 12 de `AGENTS.md`). La escribe otro agente distinto del que programó la función (revisión cruzada) o el dueño; nunca el autor. Se copia como `docs/verificaciones/<ID>.md` y la columna `evidencia_pruebas` de la fila la cita. El commit que aprueba la fila lleva la línea `Revisado-por: <revisor>`.

## Escenario

Qué hace la persona, paso a paso, en la app real (no en una prueba aislada). Por ejemplo: «Abro el cuaderno de Física III, voy a la página 3, selecciono el lazo, rodeo la fórmula y elijo Recolorear en azul».

## Datos

Archivos, cuaderno y página usados (rutas o nombres), y la versión: commit y compilación (`build/studio-x64`, Release). Nada inventado por el comando: si el comando necesitó datos, aquí se dice cuáles se le dieron.

## Resultado esperado

Qué tiene que verse y qué tiene que cambiar en el documento (o en el archivo exportado) si la función trabaja bien. Debe poder comprobarse: un número, un texto, un archivo, una posición.

## Resultado obtenido

Qué pasó de verdad, con el mismo nivel de detalle. Si algo no coincide, la fila no se aprueba.

## Capturas

Al menos dos capturas distintas de la app real, del resultado de **esta** función: antes y después. En Windows viven en `build/studio-x64/capturas/<ID>/`; en el iPad, en una corrida de GitHub Actions.

- Antes: `build/studio-x64/capturas/<ID>/antes.png`
- Después: `build/studio-x64/capturas/<ID>/despues.png`
- iPad (si aplica): `https://github.com/<dueño>/<repo>/actions/runs/<n> :: ipados_screenshots/<ID>_despues.png`

Prohibido: páginas de plantilla con el nombre de la función escrito encima, la misma imagen en dos fichas, capturas tomadas después de ejecutar otro comando, reutilizar capturas viejas.

## Revisión

- Autor de la función: <agente o persona>
- Revisor: <otro agente distinto del autor, o el dueño>
- Fecha: <AAAA-MM-DD>
- Prueba automática que falla si la función se reemplaza por «responder ok sin hacer nada» (regla 15): <nombre de la prueba>
