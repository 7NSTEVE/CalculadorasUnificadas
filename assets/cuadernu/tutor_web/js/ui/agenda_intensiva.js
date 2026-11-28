import { base, bus, ficha, pedir, urlApi } from '../nucleo/api.js';
import { TintaTexto } from '../mate/tinta.js';
import { aviso } from './avisos.js';

const MINUTOS = 15;
const DURACION = MINUTOS * 60;
const PAUSA = 5 * 60 * 1000;

function nodo(tag, txt = '', clase = '') {
  const el = document.createElement(tag);
  el.textContent = txt;
  if (clase) el.className = clase;
  return el;
}

function boton(txt, alPulsar, principal = false) {
  const b = nodo('button', txt, principal ? 'btn btn-principal' : 'btn btn-suave');
  b.type = 'button';
  b.addEventListener('click', alPulsar);
  return b;
}

function mate(txt) {
  const t = new TintaTexto(txt, { px: 18, clase: 'sin-mano' });
  t.progreso(1);
  return t.el;
}

function hora(segundos) {
  return Math.floor(segundos / 60) + ':' + String(segundos % 60).padStart(2, '0');
}

export class AgendaIntensiva {
  constructor(el, acciones, panel) {
    Object.assign(this, { el, acciones, panel });
    this.datos = null;
    this.id = '';
    this.saldo = 0;
    this.inicio = null;
    this.intervalo = null;
    this.descanso = 0;
    this.relojes = [];
    this.enPizarra = false;
    this.cola = Promise.resolve();
    this.serie = 0;
    document.addEventListener('visibilitychange', () => { if (document.hidden) this.pausar(); });
    window.addEventListener('pagehide', () => this._salida());
    bus.on('leccion:paso', ({ i, lec }) => {
      if (this.enPizarra && lec?.id === this.bloque?.leccion) {
        this.posicion = lec.pasos[i].n;
        this.guardar({ visto: true });
      }
    });
    bus.on('mini', (inicio) => { if (inicio && this.enPizarra) this.guardar({ asistido: true }); });
  }

  get bloque() {
    return this.datos?.dias.flatMap((d) => d.bloques).find((b) => b.id === this.id);
  }

  get estado() { return this.datos?.estado.bloques || {}; }

  async cargar() {
    await this.cola;
    this.datos = await pedir('/api/intensivo', { tiempo: 15000 });
  }

  siguiente() {
    const id = this.datos.estado.bloque_activo;
    if (id && (!this.estado[id]?.hecho || this.estado[id]?.pendiente)) return id;
    return this.datos.dias.flatMap((d) => d.bloques).find((b) => !this.estado[b.id]?.hecho)?.id;
  }

  async hoy(hero) {
    hero.replaceChildren(nodo('p', 'Buscando tu siguiente bloque…'));
    try {
      await this.cargar();
      if (!hero.isConnected) return;
      const id = this.siguiente();
      const [dia, turno] = (id || '').split('-').map(Number);
      const b = this.datos.dias[dia - 1]?.bloques[turno - 1];
      const retomado = this.datos.estado.bloque_activo === id;
      const abrir = boton(id ? (retomado ? 'Retomar bloque' : 'Empezar bloque') : 'Ver pendientes',
                         () => this.abrir(id || '6-8', { iniciar: Boolean(id) }), true);
      abrir.classList.add('intensivo-principal');
      abrir.dataset.bloqueHoy = id || '';
      hero.replaceChildren(nodo('h2', b?.titulo || 'Completaste el intensivo'),
        nodo('p', b ? 'Día ' + dia + ' · Bloque ' + turno + ' de 8 · 15 minutos netos' : 'Revisá qué querés retomar antes del examen.', 'portada-sub'),
        abrir);
    } catch {
      hero.replaceChildren(nodo('p', 'Por ahora no pude cargar el siguiente bloque.'),
        boton('Reintentar', () => this.hoy(hero), true));
    }
  }

  async abrirForma(forma) {
    try { await this.cargar(); }
    catch { aviso('No pude consultar el avance de la miniprueba.', { mal: true }); return; }
    const delExamen = this.datos.dias.flatMap((d) => d.bloques).filter((b) => b.leccion === forma);
    const entregada = this.datos.estado.evaluaciones?.[forma]?.entregada;
    const bloque = entregada ? delExamen.find((b) => b.tipo === 'correccion')
      : delExamen.find((b) => b.tipo === 'evaluacion' && !this.estado[b.id]?.hecho) || delExamen.at(-2);
    if (bloque) await this.abrir(bloque.id, { iniciar: !entregada });
  }

  async abrir(id, { iniciar = false, pausa = false } = {}) {
    if (this.abriendo) return;
    this.abriendo = true;
    try {
      await this.pausar();
      this._detenerReloj();
      try { await this.cargar(); }
      catch { aviso('No pude cargar el intensivo.', { mal: true }); return; }
      this.id = id || this.siguiente() || '6-8';
      if (!this.bloque) return;
      this.enPizarra = false;
      this.saldo = this.estado[this.id]?.segundos || 0;
      this.notaActual = this.estado[this.id]?.nota || '';
      this.posicion = this.estado[this.id]?.posicion || this.bloque.paso;
      this.descanso = pausa ? Date.now() + PAUSA : (this.estado[this.id]?.descanso_hasta || 0);
      const activa = !this.estado[this.id]?.hecho || this.estado[this.id]?.pendiente;
      const publicada = activa && await this.guardar({ activo: true });
      this.acciones.verAgendaIntensiva();
      this.pintar();
      if (publicada && iniciar && !this.el.hidden && !this.enDescanso()) this.iniciar();
    } finally { this.abriendo = false; }
  }

  regresar() {
    this.enPizarra = false;
    this.guardar();
    this.acciones.verAgendaIntensiva();
    this.pintar();
  }

  salir() {
    this.enPizarra = false;
    this.pausar();
    this._detenerReloj();
  }

  segundos() {
    const extra = this.inicio === null ? 0 : Math.floor((performance.now() - this.inicio) / 1000);
    return Math.min(DURACION, this.saldo + extra);
  }

  iniciar() {
    if (this.inicio !== null || this.enDescanso() || this.segundos() === DURACION || (this.estado[this.id]?.hecho && !this.estado[this.id]?.pendiente)) return;
    this.inicio = performance.now();
    this.proximo = this.saldo + 15;
    this._activarReloj();
    this._tick();
  }

  pausar() {
    if (this.inicio === null) return this.cola;
    this.saldo = this.segundos();
    this.inicio = null;
    this._detenerReloj();
    this._tick();
    return this.guardar();
  }

  enDescanso() { return Date.now() < this.descanso; }

  _activarReloj() {
    if (this.intervalo === null) this.intervalo = setInterval(() => this._tick(), 500);
  }

  _detenerReloj() {
    clearInterval(this.intervalo);
    this.intervalo = null;
  }

  controlReloj() {
    const reloj = nodo('output', '', 'agenda-tiempo');
    reloj.setAttribute('aria-live', 'off');
    reloj.setAttribute('aria-label', 'Tiempo restante del bloque');
    const b = boton('', () => this.inicio === null ? this.iniciar() : this.pausar());
    const control = nodo('div', '', 'agenda-reloj');
    control.append(reloj, b);
    this.relojes = this.relojes.filter((r) => r.reloj.isConnected);
    this.relojes.push({ reloj, b });
    this._tick();
    return control;
  }

  _tick() {
    const s = this.segundos();
    for (const { reloj, b } of this.relojes) {
      const restante = hora(DURACION - s);
      const accion = this.inicio !== null ? 'Pausar tiempo' : s ? 'Retomar tiempo' : 'Empezar tiempo';
      if (reloj.textContent !== restante) reloj.textContent = restante;
      b.hidden = s === DURACION || this.enDescanso() || (this.estado[this.id]?.hecho && !this.estado[this.id]?.pendiente);
      if (b.textContent !== accion) b.textContent = accion;
    }
    if (this.descanso && this.avisoTiempo && this.saltarDescanso) {
      const queda = Math.max(0, Math.ceil((this.descanso - Date.now()) / 1000));
      this.avisoTiempo.textContent = queda ? `Pausa de cinco minutos · ${hora(queda)}` : 'Terminó la pausa. Empezá cuando estés listo.';
      this.saltarDescanso.hidden = !queda;
      if (!queda) {
        this.descanso = 0;
        if (this.inicio === null) this._detenerReloj();
      }
    }
    if (s === DURACION && this.inicio !== null) {
      this.pausar();
      if (this.avisoTiempo) this.avisoTiempo.textContent = 'Terminó el tiempo del bloque. Tu avance quedó guardado.';
      if (this.enPizarra) bus.emit('intensivo:tiempo');
    } else if (this.inicio !== null && s >= this.proximo) {
      this.proximo = s + 15;
      this.guardar();
    }
  }

  _evento(extra) {
    return { tipo: 'intensivo', evento: 'bloque', id: this.id, segundos: this.segundos(),
      posicion: this.posicion, descanso_hasta: this.descanso, nota: this.notaActual, ...extra };
  }

  guardar(extra) {
    if (!this.id) return Promise.resolve(false);
    const cuerpo = this._evento(extra);
    const op = this.cola.then(async () => {
      try {
        const r = await pedir('/api/progreso', { metodo: 'POST', cuerpo, tiempo: 9000 });
        this.datos.estado = r.dato;
        return true;
      } catch (err) {
        aviso(err.message || 'No pude guardar el bloque.', { mal: true });
        return false;
      }
    });
    this.cola = op;
    return op;
  }

  _salida() {
    if (!this.id) return;
    const headers = { 'Content-Type': 'application/json' };
    if (ficha) headers['X-CuadernU-Token'] = ficha;
    fetch(base + '/api/progreso', { method: 'POST', headers, keepalive: true,
      body: JSON.stringify(this._evento()) }).catch(() => {});
  }

  async terminar(pendiente) {
    if (this.terminando) return;
    this.terminando = true;
    try {
      await this.pausar();
      const [d, b] = this.id.split('-').map(Number);
      if (!await this.guardar({ hecho: true, pendiente })) return;
      const sig = b === 8 ? (d < 6 ? (d + 1) + '-1' : null) : d + '-' + (b + 1);
      if (sig) await this.abrir(sig, { pausa: b < 8 });
      else this.pintar();
    } finally { this.terminando = false; }
  }

  pintar() {
    const b = this.bloque;
    if (!b) return;
    const serie = ++this.serie;
    const [dia, turno] = b.id.split('-').map(Number);
    const panel = nodo('article', '', 'agenda-bloque');
    panel.dataset.bloque = b.id;
    const cab = nodo('header', '', 'agenda-cab');
    const titulos = nodo('div');
    titulos.append(nodo('p', `Día ${dia} de 6 · Tanda ${Math.ceil(turno / 2)} de 4 · Bloque ${turno} de 8`, 'portada-sub'), nodo('h1', b.titulo));
    this.relojes = [];
    const reloj = this.controlReloj();
    cab.append(titulos, reloj);
    const descanso = nodo('div', '', 'agenda-descanso');
    this.avisoTiempo = nodo('p', '', 'agenda-estado');
    this.saltarDescanso = boton('Omitir pausa', () => {
      this.descanso = Date.now();
      this._tick();
      this.guardar();
    });
    this.saltarDescanso.hidden = !this.enDescanso();
    descanso.append(this.avisoTiempo, this.saltarDescanso);
    if (this.enDescanso()) this._activarReloj();
    const tarea = nodo('div', '', 'agenda-tarea');
    tarea.append(mate(b.tarea));
    const actividad = nodo('div', '', 'agenda-actividad');
    this._actividad(actividad, b, serie);
    const acciones = nodo('div', '', 'agenda-acciones');
    acciones.append(boton('Terminar bloque', () => this.terminar(false)));
    if (!this.estado[this.id]?.hecho) acciones.append(boton('Dejar pendiente', () => this.terminar(true)));
    panel.append(cab, descanso, tarea, actividad, acciones, this._calendario(dia));
    this.el.replaceChildren(panel);
    this._tick();
  }

  _calendario(actual) {
    const det = nodo('details', '', 'agenda-calendario');
    det.append(nodo('summary', 'Ver los seis días y tus pendientes'));
    const fecha = new Intl.DateTimeFormat('es-CR', { day: 'numeric', month: 'long', timeZone: 'UTC' });
    for (const [i, d] of this.datos.dias.entries()) {
      const fila = nodo('details');
      fila.open = actual === i + 1;
      fila.append(nodo('summary', fecha.format(new Date(d.fecha + 'T00:00:00Z')) + ' · ' + d.titulo));
      const lista = nodo('ol');
      for (const b of d.bloques) {
        const e = this.estado[b.id] || {};
        const pr = this.datos.estado.evaluaciones?.[b.leccion];
        const li = nodo('li');
        const accion = boton(b.titulo, () => this.abrir(b.id));
        if (b.id === this.id) accion.setAttribute('aria-current', 'step');
        li.append(accion);
        const estado = e.pendiente ? 'Pendiente' : b.tipo === 'evaluacion' && pr?.entregada
          ? (pr.vistas?.length ? 'Repaso' : 'Intento independiente')
          : e.asistido ? 'Con ayuda' : e.visto ? 'Visto' : e.hecho ? 'Hecho' : '';
        if (estado) li.append(nodo('small', estado));
        lista.append(li);
      }
      fila.append(lista);
      det.append(fila);
    }
    det.append(nodo('p', this.datos.formulario_reposicion
      ? 'Del 4 al 7 de diciembre podés retomar los pendientes y ubicar ecuaciones en el formulario.'
      : 'Del 4 al 7 de diciembre podés retomar los pendientes y consultar el formulario cuando esté disponible.', 'portada-sub'));
    if (this.datos.formulario_reposicion) {
      const a = nodo('a', 'Formulario de la reposición', 'hoy-enlace');
      a.href = urlApi(this.datos.formulario_reposicion);
      a.target = '_blank';
      a.rel = 'noopener';
      det.append(a);
    }
    return det;
  }

  _actividad(box, b, serie) {
    switch (b.tipo) {
      case 'diagnostico':
      case 'base':
        box.append(boton(b.tipo === 'base' && b.parte === 0 ? 'Ver ejemplo' : 'Abrir preguntas',
                         () => {
                           this.panel.datos = this.datos;
                           this.panel.abrirDiagnostico({ tipo: b.tipo, parte: b.parte, reloj: () => this.controlReloj() });
                         }, true));
        break;
      case 'pizarra':
        box.append(boton('Abrir ejercicio', async () => {
          this.enPizarra = true;
          const abierta = await this.acciones.abrir(b.leccion, { corte: '20.5', meta: b.tarea,
            desde: (this.posicion || b.paso) - 1, volverA: 'intensivo' });
          if (!abierta) this.enPizarra = false;
        }, true));
        break;
      case 'evaluacion':
      case 'correccion':
        box.append(boton(b.tipo === 'correccion' ? 'Abrir corrección' : 'Abrir enunciado',
                         () => this.panel.abrirMiniprueba(b.leccion, { parte: b.parte, correccion: b.tipo === 'correccion',
                           volverA: 'intensivo', reloj: () => this.controlReloj() }), true));
        break;
      case 'reparacion':
        this._error(box, serie);
        this._nota(box, 'Qué corregiste');
        break;
      default:
        this._nota(box, 'Tu respuesta breve');
    }
  }

  async _error(box, serie) {
    try {
      const pruebas = await Promise.all(['A', 'B'].map((id) => pedir('/api/intensivo/evaluacion/' + id)));
      if (serie !== this.serie) return;
      let peor;
      let perdidos = 0;
      for (const e of pruebas.filter((p) => p.corregida)) for (const q of e.items) {
        const n = q.criterios ? 8 - q.criterios.reduce((a, x) => a + x, 0) : q.correcta === q.entrada ? 0 : 2;
        if (n > perdidos) { peor = q; perdidos = n; }
      }
      if (peor) {
        const repetir = boton('Ver el procedimiento', () => {
          this.enPizarra = true;
          this.acciones.abrir(peor.id, { corte: '20.5', volverA: 'intensivo' });
        });
        repetir.disabled = !this.notaActual?.trim();
        box.querySelector('textarea')?.addEventListener('input', (ev) => { repetir.disabled = !ev.target.value.trim(); });
        box.prepend(mate(peor.titulo), mate(peor.enunciado), ...(peor.pide ? [mate(peor.pide)] : []), repetir);
      } else box.prepend(nodo('p', 'Elegí un procedimiento que querás comprobar de nuevo.'));
    } catch {
      if (serie === this.serie) box.prepend(nodo('p', 'Por ahora no pude recuperar los resultados.'));
    }
  }

  _nota(box, titulo) {
    const etiqueta = nodo('label', titulo, 'agenda-nota');
    const campo = nodo('textarea');
    campo.rows = 3;
    campo.maxLength = 2400;
    campo.value = this.notaActual;
    campo.addEventListener('input', () => { this.notaActual = campo.value; });
    campo.addEventListener('change', () => this.guardar());
    etiqueta.append(campo);
    box.append(etiqueta);
  }
}
