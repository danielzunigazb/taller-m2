# Arquitectura

```
Navegador (HTML + JS sin dependencias)           Servidor local (C17, libevent)              M2 (JS002)
┌──────────────────────────────┐   HTTP :8173   ┌───────────────────────────────┐  wss :28900  ┌────────┐
│ editor · asistente · procesar│◄──────────────►│ xtool-web                     │◄────────────►│ firmware│
│ máquina · control · mant.    │  fetch + vídeo │  web-design  G-code + vista   │ instruction  │  V2    │
│ localStorage + IndexedDB     │                │  web-laser   trabajo (hilo)   │ file_stream  │        │
└──────────────────────────────┘                │  web-maint   mantenimiento    │ media_stream │        │
                                                │  web-live    vídeo H.264→JPEG │              │        │
                                                │  web-color   borrador color   │              │        │
                                                │  libxtool · scene · camera    │              │        │
                                                └───────────────────────────────┘              └────────┘
```

Sin dependencias de JavaScript, sin empaquetador y sin cuenta: los archivos de `xtool/web/` se sirven tal cual desde disco
(no hace falta reiniciar el servidor para cambiar la interfaz; sí para cambiar C).

## Servidor (`xtool/src/`)

| Módulo | Responsabilidad |
|---|---|
| `xtool.c/.h` (`libxtool`) | Sesión TLS 1.2 + WebSocket (máscara de cliente), tramas `BA BE` con CRC-16/ARC, emparejamiento, token, peticiones/respuestas por `transactionId`, eventos `REPORT` |
| `xtool-ws.c`, `xtool-discover.c` | Utilidades de bajo nivel y descubrimiento |
| `xtool-cli.c` | CLI de protocolo (`xtool …`) |
| `scene.c` | Huella aproximada de la mesa para detectar movimiento entre fotos (protección extra) |
| `camera.c` | Modelo de la cámara de mesa: corrección de lente, vista cenital en mm (864×678 px = 432×339 mm), detección del material, rectificado de vídeo |
| `video.c` | Decodificación H.264 (FFmpeg) compartida |
| `job.c` | Generación de G-code (vector y bitmap), verificador `job_lint`, límites por modo |
| `web-design.c` | De cabeceras + archivo a plan validado y vista previa SVG (solo segmentos con láser) |
| `web-laser.c` | **Hilo de trabajo**: medir, cargar, iniciar, pausar, reanudar, parar, eventos de fin; registro `jobs.jsonl` |
| `web-live.c` | Vídeo en vivo: H.264 por `media_stream` → JPEG (opcionalmente rectificado) → flujo con cabecera de 5 bytes |
| `web-maint.c` | Hilo de mantenimiento: guía, medición, vibración, giroscopio, limpieza |
| `web-discover.c` | Hilo de descubrimiento de la M2: multicast UDP 224.0.1.77:20000 y, como la M2 no responde por WiFi, barrido del puerto TCP 28900 de la subred; solo IPv4 locales |
| `align.c` | Ajuste de capas por foto: mapas de tinta, correlación cruzada normalizada por FFT (escala × giro) + refinamiento, ponderada por la cobertura de la tinta de la foto; detección de la pieza por borde nítido; modo rectángulo |
| `web-fit.c` | Une cámara y `align.c`: rectifica la foto original para ajustar una capa (`/api/color/fit`) o proponer los cuatro bordes del material (`/api/surface`) |
| `web-color.c` | Normalización a RGB8, geometría, comprobación estricta de cartucho y borrador JSON |
| `web-ink.c` | Genera los datos de tinta y devuelve `gcode.zip`: por omisión con el generador nativo; con `XTOOL_INK_NATIVE=0`, ejecutando sin shell el ayudante externo (`oracle/ink_job.py`, Wine) con tiempo máximo (240 s) y comprobación previa de memoria |
| `ink-native.c` | Generador nativo de datos de tinta: separación CMYK y tramado propios, colocación por boquillas, `action`/`blank`/`config`, bloque `info` (cripto pública) y zip. Sin Wine |
| `xtool-web.c` | Servidor HTTP, rutas, estado compartido (`Mesa`), CSP, comprobaciones de `Origin`/`Host` |
| `gui/` | App SDL3 + Nuklear (referencia y respaldo) |

### Un único dueño por recurso

La M2 solo admite una sesión de vídeo y un trabajo a la vez, así que el servidor tiene exclusiones explícitas: vídeo ↔
fotos ↔ preparación; mantenimiento ↔ preparación; un trabajo activo bloquea otros. El vídeo es de solo lectura y se permite
durante un trabajo, pero se cierra solo antes de iniciar.

## Ciclo de vida de un trabajo láser

```
 idle ─stage→ preparing ─(medir + subir)→ ready ─start→ starting ─→ running ⇄ paused
                 │                          │                          │
                 └──→ failed                └──→ unknown               ├──→ finished
                                                                       └──→ stopped / unknown / failed
```

- `stage` mide el enfoque, calcula Z y sube el G-code con la Z incluida; **no** emite láser.
- `start` verifica de nuevo tapa, cabezal y posición; si la escena cambió, aborta a `unknown` y no inicia.
- Los eventos `NOTIFY-RECORD` de `/v1/platform/device/process` (por ejemplo `ready`, `start`, `resume`)
  hacen avanzar la fase. Si la M2 vuelve a `Idle` sin confirmar el resultado, la fase es `unknown`.
- **Tinta:** `stage_ink` usa el mismo hilo y las mismas fases. Comprueba reposo, tapa y escena; `web_color_readiness` (módulo,
  cartucho, tapa, CMYK, calibración); mide la altura en el centro con el desplazamiento del módulo; lee la clave del cabezal
  (`/v1/project/inkjet/params`); genera el paquete; **repite** todas las comprobaciones; va al origen, sube `gcode.zip` y carga el
  trabajo (`workhead: INKJET`, `taskID` vacío) hasta ver `WorkReady`. Los eventos de tinta llegan con `taskId` vacío y se aceptan
  como propios; un `taskId` ajeno marca «otra aplicación» igual que en el láser.
- Cada cambio de fase se escribe en `jobs.jsonl` (ver [`desarrollo.md`](desarrollo.md)).

## Interfaz (`xtool/web/`)

| Archivo | Papel |
|---|---|
| `index.html`, `mesa.css` | Estructura y estilo (Overpass; alto contraste; objetivos de clic grandes) |
| `maquina.js` | Enrutado por `#hash` (`inicio`, `nuevo`, `mesa`, `editor`, `diseno`, `maquina`, `control`, `mantenimiento`, `notificaciones`), estado y control; emite `section` |
| `proyectos.js` | Pestañas, guardado automático, abrir/exportar `.m2p`, plantillas |
| `asistente.js` | Foto → máscara → recomendaciones → objetivo → material |
| `editor.js` | Estado del editor, interacción con el lienzo SVG, historial, capas y exportación |
| `editor-geometry.js` | Formas, trayectorias Bézier, transformaciones y coordenadas locales/de mesa |
| `editor-division.js` | Geometría en mm para la vista previa y los cortes definitivos de una división |
| `fuentes.js`, `formas.js` | Selector de fuentes; biblioteca de formas, plantillas y materiales de referencia |
| `procesar.js`, `diseno.js` | Del proyecto a trabajos; colocación, cálculo, comprobaciones y preparación |
| `video.js` | Visor de vídeo en vivo (usado en Máquina y Procesar) |
| `laser.js`, `trabajo.js` | Barra de trabajo y controles; avance, ETA y animación del recorrido |
| `mantenimiento.js`, `mesa.js` | Mantenimiento; «Dividir hoja» |
| `notificaciones.js` | Historial de avisos observados en el navegador y controles para cerrar avisos en línea |

Los scripts usan `'use strict'` y mantienen sus funciones privadas en un bloque o ámbito propio.
`editor-geometry.js` y `editor-division.js` se cargan antes de `editor.js`; `window.editor` sigue siendo la
interfaz del editor para proyectos, plantillas y procesamiento.

### Datos en el navegador

| Clave | Contenido |
|---|---|
| `localStorage` `m2.active.v2`, `m2.projects.v2` | Último proyecto abierto e índice antiguo, leído al migrar |
| IndexedDB `taller-m2` / `files` | `m2.projects.v2` (índice con versiones), `doc:<id>` (objetos, foto, máscara, objetivo, ajustes) y `font:<nombre>` (fuentes subidas) |
| `localStorage` `m2.presets.v1` | Materiales guardados por ti |
| `localStorage` `m2.job.v1` | Inicio/fin del último trabajo para el seguimiento |
| `localStorage` `m2.fonts.local.v1` | Lista de fuentes del sistema |
| `localStorage` `m2.language` | Preferencia de idioma (`es` o `en`) |
| `localStorage` `m2.notifications.v1` | Últimos 200 avisos, hora de recepción, origen y mensaje |
| `sessionStorage` `m2.laser.dismissed` | Identificador del aviso de trabajo cerrado en esta pestaña; se conserva al recargar |

El índice y sus documentos se actualizan en una sola transacción. Las pestañas avisan de cambios a través de
`BroadcastChannel`; el autoguardado comprueba la versión del documento antes de escribir.

El seguimiento activo refleja el estado del servidor. En **Procesar**, el resultado de un trabajo terminado solo se muestra
si corresponde al plan del diseño actual. Los avisos se registran aparte; cerrar uno no cambia el estado de la M2.

### Formato `.m2p`

JSON: `{"format":"taller-m2-project","version":1,"name":…,"doc":{…}}`. El `doc` contiene `objs` (rect, ellipse, line, poly,
star, path, text, image; cada uno con posición, tamaño, giro, reflejos, capa y `op`; las imágenes pueden llevar `crop` —fracciones `{x,y,w,h}` de la imagen original—, `clipMask` y `adj` `{b,c,inv}`: brillo y contraste −100…100, invertir), y opcionalmente `photo`, `mask`, `goal`,
`tone` y `defaults`.

## Coordenadas

Mesa de **432 × 339 mm**, origen arriba a la izquierda. La vista cenital rectificada mide 864×678 px (2 px/mm); el editor y
el servidor comparten esas coordenadas, de modo que lo dibujado coincide con lo que ve la cámara. El modelo de cámara está
calibrado para fotos de 2592×1944 y se escala al tamaño real del vídeo (1280×960).

**Aviso de escala:** en el centro de la mesa la vista cenital muestra los objetos al ~0,93 de su tamaño real (medido imprimiendo
en coordenadas de máquina; ver [`estado.md`](estado.md)). Lo que el servidor manda a la máquina (impresión, láser) está en
milímetros de máquina; lo que se mide sobre la foto no se ha corregido.
