# Fichas de verificación

Una ficha por cada fila de `docs/matriz/matriz_987.csv` que pasa a «Implementado completamente» o «Verificado por otro agente» (reglas 10, 11 y 12 de `AGENTS.md`). Se copian de [`PLANTILLA.md`](PLANTILLA.md) con el nombre `<ID>.md`.

El control de higiene (`tools/check_workspace_hygiene.py`) rechaza una fila aprobada si:

- no tiene ficha, o le falta alguna sección (Escenario, Datos, Resultado esperado, Resultado obtenido, Capturas, Revisión);
- la columna `evidencia_pruebas` no cita la ficha;
- tiene menos de dos capturas distintas, una captura no existe o no está en `build/studio-x64/capturas/<ID>/`;
- usa la misma captura que otra fila;
- el autor y el revisor son el mismo, o falta la fecha.

El hook de mensaje de commit exige `Revisado-por: <revisor>` (o la autorización del dueño) al cambiar el estado de una fila, y rechaza que un agente apruebe filas que programó él mismo.

La revisión nunca frena el trabajo: mientras espera, la fila queda «A medias» con la nota «pendiente de revisión». Lo que ningún control automático puede comprobar es si la captura muestra **de verdad** la función funcionando bien. Eso lo comprueba el revisor, y el dueño lo revisa por tandas cuando puede. Si encuentra una aprobación falsa, se revierten todas las de ese revisor y de ese autor.
