/**
 * Diagnóstico de bases (1 pregunta a la vez con refuerzo inmediato) y Minipruebas A/B
 * cronometradas de 60 min (30 pts: 3 selecciones × 2 pts + 3 desarrollos × 8 pts con rúbrica 2/4/2),
 * conectadas al motor local `/api/intensivo` y al progreso persistente.
 */

import { TintaTexto } from '../mate/tinta.js';
import { base, ficha, pedir, urlApi } from '../nucleo/api.js';
import { aviso } from './avisos.js';

function texto(txt, px = 17) {
  const t = new TintaTexto(txt || '', { px, clase: 'sin-mano' });
  t.progreso(1);
  return t.el;
}

function documento(rotulo, url) {
  const panel = document.createElement('details');
  const etiqueta = document.createElement('summary');
  etiqueta.textContent = rotulo;
  const imagen = document.createElement('img');
  imagen.alt = rotulo;
  panel.addEventListener('toggle', () => {
    if (panel.open && !imagen.getAttribute('src')) imagen.src = urlApi(url);
  });
  panel.append(etiqueta, imagen);
  return panel;
}

function graficaDiagnostico() {
  const g = document.createElement('div');
  g.className = 'int-grafica';
  g.innerHTML = `<svg viewBox="0 0 240 116" role="img" aria-label="Diagrama de presión y volumen. A está a la izquierda y B a la derecha sobre el mismo tramo horizontal.">
    <path d="M36 16V91H219m-184-71 2-4 3 4m175 68 4 3-4 3" fill="none" stroke="currentColor"/>
    <path d="M78 45H183" fill="none" stroke="var(--azul)" stroke-width="3"/>
    <g fill="currentColor"><circle cx="78" cy="45" r="4"/><circle cx="183" cy="45" r="4"/>
    <text x="16" y="23">p</text><text x="217" y="108">V</text><text x="73" y="34">A</text><text x="178" y="34">B</text></g>
  </svg>`;
  return g;
}

export class PanelIntensivo {
  constructor({ acciones }) {
    this.acciones = acciones;
    this.datos = null;
    this.dlg = null;
    this.cola = Promise.resolve();
    this.borradores = new Map();
    this.apertura = 0;
    window.addEventListener('pagehide', () => {
      const headers = { 'Content-Type': 'application/json' };
      if (ficha) headers['X-CuadernU-Token'] = ficha;
      for (const cuerpo of this.borradores.values()) {
        fetch(base + '/api/progreso', { method: 'POST', headers, keepalive: true,
          body: JSON.stringify(cuerpo) }).catch(() => {});
      }
    });
    this.el = document.createElement('section');
    this.el.className = 'intensivo-panel';
    this.el.setAttribute('aria-label', 'Diagnóstico rápido y Minipruebas de 30 puntos');
  }

  _guardar(cuerpo) {
    const operacion = this.cola.then(() => pedir('/api/progreso', { metodo: 'POST', cuerpo }));
    this.cola = operacion.catch(() => {});
    return operacion;
  }

  async _borrador(clave) {
    const datos = this.borradores.get(clave);
    if (!datos) return true;
    try {
      await this._guardar(datos);
      if (this.borradores.get(clave) === datos) this.borradores.delete(clave);
      return true;
    } catch {
      aviso('No pude guardar esa respuesta.', { mal: true });
      return false;
    }
  }

  async cargarYPintar() {
    try {
      this.datos = await pedir('/api/intensivo', { tiempo: 15000 });
    } catch {
      this.el.hidden = true;
      return;
    }
    this.el.hidden = false;
    this._pintarResumen();
  }

  _pintarResumen() {
    this.el.replaceChildren();
    const d = this.datos;
    if (!d) return;

    const diag = d.diagnostico || { reactivos: [], refuerzo: null };
    const contestados = diag.reactivos.filter((r) => r.elegida !== undefined).length;
    const aciertos = diag.reactivos.filter((r) => r.elegida !== undefined && r.elegida === r.correcta).length;

    const cab = document.createElement('div');
    cab.className = 'int-cab';
    const tit = document.createElement('strong');
    tit.textContent = 'Comprobación real de dominio (sin mirar soluciones)';
    const sub = document.createElement('small');
    sub.textContent = `Diagnóstico base: ${contestados}/${diag.reactivos.length} (${aciertos} aciertos) · Dos minipruebas reservadas de 60 min sobre 30 puntos (rúbrica 2+4+2).`;
    cab.append(tit, sub);

    const fila = document.createElement('div');
    fila.className = 'int-acc';

    const bDiag = document.createElement('button');
    bDiag.type = 'button';
    bDiag.className = 'btn btn-suave';
    bDiag.dataset.intensivo = 'diagnostico';
    bDiag.textContent = contestados < diag.reactivos.length ? 'Hacer diagnóstico base (5 min)' : 'Revisar diagnóstico base';
    bDiag.addEventListener('click', () => this.abrirDiagnostico());

    const bA = document.createElement('button');
    bA.type = 'button';
    bA.className = 'btn btn-principal';
    bA.dataset.intensivo = 'miniprueba-A';
    bA.textContent = 'Miniprueba A (60 min · 30 pts)';
    bA.addEventListener('click', () => this.acciones.minipruebaIntensiva('A'));

    const bB = document.createElement('button');
    bB.type = 'button';
    bB.className = 'btn btn-suave';
    bB.dataset.intensivo = 'miniprueba-B';
    bB.textContent = 'Miniprueba B (60 min · 30 pts)';
    bB.addEventListener('click', () => this.acciones.minipruebaIntensiva('B'));

    fila.append(bDiag, bA, bB);

    if (d.formulario_reposicion) {
      const aForm = document.createElement('a');
      aForm.className = 'btn btn-suave';
      aForm.href = urlApi(d.formulario_reposicion);
      aForm.target = '_blank';
      aForm.rel = 'noopener';
      aForm.textContent = 'Abrir formulario oficial de reposición';
      fila.appendChild(aForm);
    }

    this.el.append(cab, fila);
  }

  abrirDiagnostico({ tipo = '', parte = null, reloj = null } = {}) {
    if (!this.datos) return;
    if (this.dlg) this.dlg.remove();
    const dlg = document.createElement('dialog');
    dlg.className = 'visor visor-ciega';
    dlg.setAttribute('aria-label', 'Diagnóstico rápido de bases');

    const cab = document.createElement('div');
    cab.className = 'visor-form-cab';
    const tit = document.createElement('strong');
    tit.textContent = 'Diagnóstico base · 1 pregunta a la vez';
    const cerrar = document.createElement('button');
    cerrar.type = 'button';
    cerrar.className = 'btn';
    cerrar.textContent = 'Cerrar';
    cerrar.addEventListener('click', () => dlg.close());
    cab.append(tit);
    if (reloj) cab.append(reloj());
    cab.append(cerrar);

    const cuerpo = document.createElement('div');
    cuerpo.className = 'ciega-cuerpo';

    const esBase = tipo === 'base';
    const ejemploSolo = esBase && parte === 0;
    const inicio = tipo === 'diagnostico' && parte === 1 ? 3 : 0;
    const fin = tipo === 'diagnostico' && parte === 0 ? 3 : this.datos.diagnostico.reactivos.length;
    const pendiente = this.datos.diagnostico.reactivos.findIndex((q, i) => i >= inicio && i < fin && q.elegida === undefined);
    let idx = esBase ? fin : Math.max(inicio, pendiente);
    const pintarPaso = () => {
      cuerpo.replaceChildren();
      const lista = this.datos.diagnostico.reactivos || [];
      const ref = this.datos.diagnostico.refuerzo;
      const esRef = esBase || (!tipo && idx >= lista.length);
      const q = esRef ? ref : idx < fin ? lista[idx] : null;
      if (!q) {
        const fin = document.createElement('p');
        fin.textContent = 'Completaste las preguntas de este bloque.';
        cuerpo.appendChild(fin);
        return;
      }

      const badge = document.createElement('small');
      badge.className = 'ciega-nota';
      badge.textContent = esRef ? (ejemploSolo ? 'Ejemplo básico' : 'Intento con otro dato') : `Pregunta ${idx + 1} de ${lista.length}`;
      cuerpo.appendChild(badge);

      if (esRef && q.ejemplo && (ejemploSolo || !tipo)) {
        const ej = document.createElement('div');
        ej.className = 'ciega-enun';
        ej.append(texto(q.ejemplo, 17));
        cuerpo.appendChild(ej);
      }
      if (q.grafica) cuerpo.appendChild(graficaDiagnostico());
      if (ejemploSolo) return;

      const preg = document.createElement('div');
      preg.className = 'ciega-enun';
      preg.appendChild(texto(q.pregunta, 19));
      cuerpo.appendChild(preg);
      if (q.id.startsWith('formulario')) cuerpo.appendChild(documento('Hoja del primer parcial', '/api/formulario/p1/hoja.png'));

      const ops = document.createElement('div');
      ops.className = 'quiz';
      const feed = document.createElement('div');
      feed.className = 'ciega-pista-txt';

      (q.opciones || []).forEach((opTxt, oi) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.appendChild(texto(opTxt, 16));
        if (q.elegida !== undefined) {
          b.disabled = true;
          if (oi === q.correcta) b.classList.add('bien');
          else if (oi === q.elegida) b.classList.add('mal');
        }
        b.addEventListener('click', async () => {
          ops.querySelectorAll('button').forEach((x) => { x.disabled = true; });
          try {
            const res = await this._guardar({ tipo: 'intensivo', evento: 'diagnostico', id: q.id, opcion: oi });
            if (res.diagnostico) this.datos.diagnostico = res.diagnostico;
            this._pintarResumen();
            pintarPaso();
          } catch {
            ops.querySelectorAll('button').forEach((x) => { x.disabled = false; });
            aviso('No pude guardar esa respuesta.', { mal: true });
          }
        });
        ops.appendChild(b);
      });
      cuerpo.appendChild(ops);

      if (q.elegida !== undefined) {
        const bien = q.elegida === q.correcta;
        feed.appendChild(texto(`${bien ? '**Correcto.** ' : '**Ojo.** '}${q.explicacion || ''}`, 16));
        cuerpo.appendChild(feed);
        const nav = document.createElement('div');
        nav.className = 'fila-botones';
        if (!esRef) {
          const bSig = document.createElement('button');
          bSig.type = 'button';
          bSig.className = 'btn btn-principal';
          bSig.textContent = idx + 1 < fin ? 'Siguiente pregunta' : tipo ? 'Terminar preguntas' : 'Ir al refuerzo';
          bSig.addEventListener('click', () => { idx += 1; pintarPaso(); });
          nav.appendChild(bSig);
        }
        cuerpo.appendChild(nav);
      }
    };

    pintarPaso();
    dlg.append(cab, cuerpo);
    dlg.addEventListener('close', () => { dlg.remove(); if (this.dlg === dlg) this.dlg = null; });
    document.body.appendChild(dlg);
    this.dlg = dlg;
    dlg.showModal();
  }

  async abrirMiniprueba(forma = 'A', { parte = null, correccion = false, volverA = '', reloj = null } = {}) {
    const intento = ++this.apertura;
    let ev;
    try {
      await this.cola;
      ev = await pedir(`/api/intensivo/evaluacion/${encodeURIComponent(forma)}`, { tiempo: 20000 });
    } catch {
      aviso(`No pude abrir la Miniprueba ${forma}.`, { mal: true });
      return;
    }
    if (intento !== this.apertura) return;
    if (correccion && !ev.entregada) {
      aviso('Entregá el intento para abrir la corrección.');
      return;
    }
    this._mostrarMiniprueba(ev, { parte, volverA, reloj });
  }

  _mostrarMiniprueba(ev, { parte, volverA, reloj }) {
    if (this.dlg) this.dlg.remove();
    const dlg = document.createElement('dialog');
    dlg.className = 'visor visor-ciega mini-prueba';
    dlg.dataset.miniprueba = ev.id;
    dlg.setAttribute('aria-label', `Miniprueba ${ev.id}`);

    const cab = document.createElement('div');
    cab.className = 'visor-form-cab';
    const tit = document.createElement('strong');
    const esMiniprueba = ev.id === 'A' || ev.id === 'B';
    tit.textContent = esMiniprueba ? `Miniprueba ${ev.id} · ${parte === null ? '60 min' : `bloque ${parte + 1} de 4`}` : 'Práctica independiente';
    const cerrar = document.createElement('button');
    cerrar.type = 'button';
    cerrar.className = 'btn';
    cerrar.textContent = 'Cerrar';
    cerrar.addEventListener('click', () => dlg.close());
    cab.append(tit);
    if (reloj) cab.append(reloj());
    cab.append(cerrar);

    const cuerpo = document.createElement('div');
    cuerpo.className = 'ciega-cuerpo';

    const avisoModo = document.createElement('p');
    avisoModo.className = 'ciega-nota';
    const puntajes = document.createElement('ul');
    puntajes.className = 'int-puntajes';
    const actualizarPuntaje = () => {
      const estado = ev.vistas.length ? 'Repaso con ejercicios conocidos' : 'Intento independiente';
      avisoModo.textContent = ev.entregada
        ? `${estado} · ${ev.puntos}/${ev.maximo} puntos${ev.corregida ? '' : ' · Falta corregir los desarrollos'}`
        : 'Soluciones y pistas cerradas hasta entregar. Usá las hojas oficiales y tu calculadora.';
      puntajes.hidden = !ev.corregida || !esMiniprueba || parte !== null;
      if (!puntajes.hidden) {
        puntajes.replaceChildren(...[1, 2, 3].map((parcial) => {
          const li = document.createElement('li');
          const puntos = ev.items.filter((q) => q.parcial === parcial).reduce((suma, q) => {
            return suma + (q.criterios ? q.criterios.reduce((a, n) => a + n, 0) : q.entrada === q.correcta ? 2 : 0);
          }, 0);
          li.textContent = `Parcial ${parcial} · ${puntos}/10`;
          return li;
        }));
      }
    };
    actualizarPuntaje();
    cuerpo.append(avisoModo, puntajes);

    if (Array.isArray(ev.vistas) && ev.vistas.length) {
      const av = document.createElement('p');
      av.className = 'ciega-nota';
      av.textContent = `${ev.vistas.length} ${ev.vistas.length === 1 ? 'ejercicio conocido' : 'ejercicios conocidos'}. Este intento cuenta como repaso.`;
      cuerpo.appendChild(av);
    }

    const editables = new Set();
    ev.items.forEach((q, idx) => {
      if (parte !== null && (parte === 0 ? idx > 2 : idx !== parte + 2)) return;
      const card = document.createElement('section');
      card.className = 'seccion';
      card.dataset.reactivo = q.id;
      const h = document.createElement('h3');
      h.textContent = `${idx + 1}. Parcial ${q.parcial} · ${q.inciso ? `Desarrollo inciso ${q.inciso.toUpperCase()} (8 pts)` : 'Selección (2 pts)'}`;
      card.appendChild(h);
      card.appendChild(texto(q.enunciado, 17));
      if (q.pide) {
        const pd = document.createElement('p');
        pd.className = 'ciega-nota';
        pd.appendChild(texto(q.pide, 17));
        card.appendChild(pd);
      }
      const recursos = document.createElement('div');
      recursos.className = 'int-recursos';
      if (q.recorte?.url) recursos.append(documento('Ver enunciado original', q.recorte.url));
      if (q.formulario?.hoja_url) recursos.append(documento(`Hoja del parcial ${q.parcial}`, q.formulario.hoja_url));
      if (recursos.childElementCount) card.append(recursos);
      const clave = `${ev.id}:${idx}`;
      const respuesta = (entrada) => {
        this.borradores.set(clave, { tipo: 'intensivo', evento: 'respuesta', id: ev.id, i: idx, entrada });
        editables.add(clave);
      };

      if (!q.inciso && q.opciones) {
        const ops = document.createElement('div');
        ops.className = 'opciones';
        for (const [L, val] of Object.entries(q.opciones)) {
          const b = document.createElement('button');
          b.type = 'button';
          b.className = 'opcion';
          b.style.textAlign = 'left';
          b.style.width = '100%';
          b.disabled = Boolean(ev.entregada);
          b.setAttribute('aria-pressed', String(q.entrada === L));
          b.innerHTML = `<span class="opcion-letra">${L}</span>`;
          b.appendChild(texto(val, 15));
          b.addEventListener('click', () => {
            ops.querySelectorAll('.opcion').forEach((x) => x.setAttribute('aria-pressed', 'false'));
            b.setAttribute('aria-pressed', 'true');
            respuesta(L);
            this._borrador(clave);
          });
          ops.appendChild(b);
        }
        card.appendChild(ops);
        if (ev.entregada && q.correcta) {
          const ok = q.entrada === q.correcta;
          const st = document.createElement('p');
          st.className = `sim-feed ${ok ? 'bien' : 'mal'}`;
          st.textContent = ok ? `Correcta (${q.correcta}) · 2/2 pts` : `Correcta: ${q.correcta} (marcaste ${q.entrada || '—'}) · 0/2 pts`;
          card.appendChild(st);
        }
      } else {
        const ta = document.createElement('textarea');
        ta.rows = 3;
        ta.className = 'ciega-inp';
        ta.style.width = '100%';
        ta.value = this.borradores.get(clave)?.entrada ?? q.entrada ?? '';
        ta.disabled = Boolean(ev.entregada);
        ta.maxLength = 2400;
        ta.setAttribute('aria-label', `Tu respuesta al reactivo ${idx + 1}`);
        ta.placeholder = 'Escribí el planteo, la cuenta, el signo y las unidades.';
        ta.addEventListener('input', () => respuesta(ta.value));
        ta.addEventListener('change', () => this._borrador(clave));
        card.appendChild(ta);

        if (ev.entregada && q.rubrica) {
          const rub = document.createElement('div');
          rub.className = 'ciega-enun';
          rub.append(
            texto(`**Planteo (0–2):** ${q.rubrica.planteo}`, 15),
            texto(`**Desarrollo (0–4):** ${q.rubrica.desarrollo}`, 15),
            texto(`**Resultado esperado (0–2):** ${(q.rubrica.resultado || []).join(' · ')}`, 15),
          );
          const filaRub = document.createElement('div');
          filaRub.className = 'rubrica-fila';
          const guardar = document.createElement('button');
          guardar.type = 'button';
          guardar.className = 'btn btn-suave';
          guardar.textContent = 'Guardar puntaje';
          const selects = [['Planteo', 2], ['Desarrollo', 4], ['Resultado y unidades', 2]].map(([lbl, max], ci) => {
            const lab = document.createElement('label');
            lab.textContent = lbl;
            const sel = document.createElement('select');
            sel.append(new Option('Elegí', '', !q.criterios, !q.criterios));
            for (let v = 0; v <= max; v += 1) {
              const o = document.createElement('option');
              o.value = String(v); o.textContent = `${v}/${max}`; o.selected = q.criterios?.[ci] === v;
              sel.appendChild(o);
            }
            sel.addEventListener('change', () => { guardar.disabled = selects.some((s) => s.value === ''); });
            lab.appendChild(sel);
            filaRub.appendChild(lab);
            return sel;
          });
          guardar.disabled = true;
          guardar.addEventListener('click', async () => {
            guardar.disabled = true;
            try {
              const criterios = selects.map((s) => Number(s.value));
              await this._guardar({ tipo: 'intensivo', evento: 'rubrica', id: ev.id, i: idx, criterios });
              ev.puntos += criterios.reduce((a, n) => a + n, 0) - (q.criterios?.reduce((a, n) => a + n, 0) || 0);
              q.criterios = criterios;
              ev.corregida = ev.items.every((item) => !item.inciso || item.criterios);
              actualizarPuntaje();
            } catch {
              guardar.disabled = false;
              aviso('No pude guardar el puntaje.', { mal: true });
            }
          });
          filaRub.append(guardar);
          const bAbrir = document.createElement('button');
          bAbrir.type = 'button';
          bAbrir.className = 'btn btn-suave';
          bAbrir.textContent = 'Abrir solución en la pizarra';
          bAbrir.addEventListener('click', () => { dlg.close(); this.acciones.abrir(q.id, { corte: '20.5', volverA }); });
          rub.append(filaRub, bAbrir);
          card.appendChild(rub);
        }
      }
      if (!ev.entregada) {
        const marca = document.createElement('input');
        marca.type = 'checkbox';
        marca.checked = ev.vistas.includes(q.id);
        marca.disabled = marca.checked;
        const etiqueta = document.createElement('label');
        etiqueta.className = 'int-conocida';
        etiqueta.append(marca, 'Ya vi la solución');
        marca.addEventListener('change', async () => {
          marca.disabled = true;
          try {
            await this._guardar({ tipo: 'intensivo', evento: 'conocida', id: ev.id, i: idx });
            ev.vistas.push(q.id);
            etiqueta.lastChild.textContent = 'Cuenta como repaso';
          } catch {
            marca.disabled = false;
            marca.checked = false;
            aviso('No pude guardar que ya conocías la solución.', { mal: true });
          }
        });
        card.append(etiqueta);
      }
      cuerpo.appendChild(card);
    });

    if (!ev.entregada && (parte === null || parte === 3)) {
      const bEnt = document.createElement('button');
      bEnt.type = 'button';
      bEnt.className = 'btn btn-principal';
      bEnt.textContent = esMiniprueba ? `Entregar miniprueba ${ev.id}` : 'Entregar intento';
      bEnt.addEventListener('click', async () => {
        bEnt.disabled = true;
        try {
          const guardados = await Promise.all([...this.borradores.keys()].filter((k) => k.startsWith(ev.id + ':')).map((k) => this._borrador(k)));
          if (guardados.some((ok) => !ok)) return;
          await this._guardar({ tipo: 'intensivo', evento: 'entregar', id: ev.id });
          this.abrirMiniprueba(ev.id, { parte, volverA, reloj });
        } catch {
          aviso('No pude entregar el intento.', { mal: true });
        } finally { bEnt.disabled = false; }
      });
      cuerpo.appendChild(bEnt);
    }

    dlg.append(cab, cuerpo);
    dlg.addEventListener('close', () => {
      for (const clave of editables) this._borrador(clave);
      dlg.remove();
      if (this.dlg === dlg) this.dlg = null;
    });
    document.body.appendChild(dlg);
    this.dlg = dlg;
    dlg.showModal();
  }
}
