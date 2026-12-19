# API HTTP del servidor local

Base: `http://127.0.0.1:8173`. Es la API **interna** de la interfaz web, no un contrato estable: puede cambiar sin aviso.

## Reglas comunes

- El servidor solo escucha en `127.0.0.1:8173` y rechaza cualquier `Host` distinto (403).
- Todo `POST` exige `Origin: http://127.0.0.1:8173` y una cabecera **`X-Mesa`** con la «intención» de la ruta (tabla de abajo).
  Sin ellas responde 403. Es una defensa frente a páginas ajenas, no autenticación.
- Los cuerpos de los `POST` de acción van vacíos; los datos viajan en cabeceras `X-Mesa-*`. Excepciones: diseño/color
  (archivo en el cuerpo, máx. 8 MB) y mantenimiento (JSON).
- Errores: texto plano en español. `409` = estado incompatible (otro trabajo, vídeo abierto, no está en reposo, revisión
  caducada…); `503` = no hay conexión con la M2.
- Las respuestas llevan una CSP estricta (sin scripts ni estilos en línea).

## Intenciones (`X-Mesa`)

| Valor | Rutas |
|---|---|
| `foto` | `/api/capture`, `/api/review`, `/api/machine/photo`, `/api/surface` |
| `design` | `/api/design/preview` |
| `color` | `/api/color/preview`, `/api/color/fit`, `/api/color/prepare` |
| `buscar` | `/api/machine/discover` (POST) |
| `conectar` | `/api/machine/connect` (POST; IP en `X-Mesa-Host`, solo redes locales) |
| `laser` | `/api/laser` (POST) |
| `video` | `/api/machine/live` (POST) |
| `maintenance` | `/api/maintenance` (POST) |
| `luz` | `/api/machine/light` |
| `control` | `/api/machine/control` |

## Estáticos

`GET /` → `index.html`; `/mesa.css`; cualquier `/<nombre>.js` de `xtool/web/` (solo `a-z`, `0-9`, `-`, `.`);
`/overpass-regular.ttf`, `/overpass-bold.ttf`; `/favicon.ico` → 204.

## Cámara y escena

| Ruta | Descripción |
|---|---|
| `POST /api/capture` | Foto nueva de la mesa, rectificada (JPEG 864×678). Devuelve `X-Mesa-Captura`, un identificador opaco que caduca al reiniciar |
| `POST /api/review` | Segunda foto para comparar con la anterior. Cabecera `X-Mesa-Captura`; al revisar un plan, también `X-Mesa-Plan` y `X-Mesa-Instance`. Responde `X-Mesa-Material: igual` o `cambio` |
| `POST /api/surface` | Reconoce los bordes en la captura indicada por `X-Mesa-Captura` (409 si ya no es la última). JSON `{found, cx, cy, w, h, angle, area}` o `{found:false, reason}`. Las medidas se devuelven sin margen de corte. |
| `POST /api/machine/photo` | Captura de una cámara: `X-Mesa-Camera: far \| near \| side` |

## Diseño y color

| Ruta | Descripción |
|---|---|
| `POST /api/design/preview` | Cuerpo: SVG, PNG o JPG. Cabeceras: `X-Mesa-Format` (`svg`/`image`), `-Operation` (`cut`, solo SVG, o `engrave`), `-X`, `-Y`, `-Width`, `-Rotation` (−180…180, solo SVG), `-Thickness` (0–30), `-Power`, `-Speed`, `-Passes` (1–10), `-Method` (`threshold`/`dither`), `-Pitch` (0,2–0,6), `-Threshold`, `-Captura`. Devuelve SVG de la vista previa con `X-Mesa-Seconds` y `X-Mesa-Plan` |
| `POST /api/color/preview` | Cuerpo: PNG/JPG. `X-Mesa-X`, `-Y`, `-Width`, `-Captura`. Devuelve PNG de vista previa con `X-Mesa-Plan`, `X-Mesa-Bounds` (`x,y,w,h` en mm) y `X-Mesa-Ink-Helper` (`yes`/`no`: hay generador de tinta) |
| `POST /api/color/prepare` | `X-Mesa-Plan`, `X-Mesa-Instance`. Comprueba módulo y cartucho y toma una captura; no mide ni envía nada |
| `GET /api/color/source?plan=…` | PNG RGB8 del borrador |
| `GET /api/color/draft?plan=…` | JSON del borrador (`paquete_para_firmware:false`) |

Los id de plan son por arranque del servidor; no valen tras reiniciar. Los de color empiezan por `c`.

## Trabajo láser

`GET /api/laser` → `{phase, plan, instance, message, pending, distance?, settings?}`.
`instance` identifica el arranque del servidor y también se devuelve como `X-Mesa-Instance` en las vistas previas de láser y color.
El seguimiento compara tanto el plan como la instancia porque los números de plan se reutilizan al reiniciar.
Fases: `idle`, `preparing`, `ready`, `starting`, `running`, `paused`, `stopping`, `stopped`, `finished`, `failed`, `unknown`.

`POST /api/laser` con `X-Mesa: laser`, `X-Mesa-Plan` (debe ser el plan actual; los de color empiezan por `c`), `X-Mesa-Instance` (debe coincidir con el arranque actual) y `X-Mesa-Action`:

| Acción | Requisitos adicionales |
|---|---|
| `stage` | `X-Mesa-Present: yes`; revisión con otra foto de ≤ 3 min; sin vídeo ni mantenimiento. Mide, calcula Z y carga; láser apagado |
| `start` | `X-Mesa-Present: yes`; trabajo `ready` y preparado hace ≤ 3 min |
| `pause` | Trabajo `running` |
| `resume` | `X-Mesa-Present: yes`; trabajo `paused` |
| `stop` | Trabajo activo |

Con un plan de color, `stage` mide la altura sobre el centro de la pieza, genera los datos de tinta (por omisión con el
generador nativo), los sube como `gcode.zip` (`INKJET`) y deja el trabajo listo. Si se selecciona el modo externo y falta el
ayudante, devuelve `409`. `pause` y `resume` no existen para tinta.
`GET /api/laser` añade `settings.kind: "ink"` y el id `c<N>`.

Responde `202` («Mando en curso»): el resultado se sigue sondeando con `GET /api/laser`.

La pantalla **Notificaciones** guarda en el navegador los avisos que presenta la interfaz. Consultar su historial o cerrar
un aviso no usa una ruta HTTP ni modifica el estado del trabajo.

## Máquina

| Ruta | Descripción |
|---|---|
| `GET /api/machine` | Estado (cabezal, tapa, trabajo, posición, luces, elevador `pallet`, tinta…). `409` mientras haya trabajo o mantenimiento |
| `POST /api/machine/light` | `X-Mesa-Light`, `X-Mesa-Brightness` |
| `POST /api/machine/control` | `X-Mesa-Action`: `x-`, `x+`, `y-`, `y+` (valor 1, 5 o 10 mm), `home`, `home-z`, `head-fan` (0/1), `air`, `extract` (0–100); `X-Mesa-Value` |
| `GET /api/machine/live` | `{open}` |
| `POST /api/machine/live` | Abre el vídeo (respuesta en flujo). `X-Mesa-Camera`, `X-Mesa-Rectify: yes` (solo cámara `far`) |
| `GET /api/maintenance` | `{id, phase, action, message, running, stopping, uncertain, guideGuard, laserBusy, live}` |
| `POST /api/maintenance` | JSON `{action, name?, confirmed}`; acciones: `guide-on`, `guide-off`, `distance`, `vibration`, `stop-vibration`, `gyro`, `clean-head`, `clean-sensor`, `beep-on`, `beep-off`, `rename`, `verify-idle` |

### Flujo de vídeo

Respuesta binaria continua: tramas `[tipo:1][longitud:4 big-endian][carga]`; tipo `1` = JPEG, tipo `2` = mensaje de error
(UTF-8). Longitud máxima 1 MiB. Una sola sesión a la vez; el servidor cierra la cámara antes de liberar la sesión. Con
`X-Mesa-Rectify: yes` el JPEG es la vista cenital de 864×678 px (2 px/mm).

## Última capa de color impresa

`GET /api/color/last` → `{x, y, width, angle, time, age}`: centro (mm), ancho de la imagen sin girar (mm), giro (grados) y
momento (época y segundos transcurridos) de la última impresión de color que se **inició** desde esta máquina. `404` si no
hay ninguna. Se guarda en `~/.local/state/xtool/last-color.json` (`XTOOL_LAST_COLOR`). Repetir esos valores con la imagen del
mismo lienzo pone la capa siguiente exactamente encima sin usar la foto; solo vale si la hoja no se movió.

## Descubrimiento y conexión de máquina

| Ruta | Descripción |
|---|---|
| `GET /api/machine/discover` | `{running, round, current, devices:[{ip, name, sn, code, firmware, m2, scan}]}`. `scan:true` = encontrada solo por el puerto 28900 |
| `POST /api/machine/discover` | Inicia la búsqueda (multicast 224.0.1.77:20000 + barrido TCP 28900 de la subred, ~7 s). 409 si ya hay una |
| `POST /api/machine/connect` | Cambia la M2 en uso. Comprueba antes que es una JS002 ya autorizada; 409 con trabajo, mantenimiento o vídeo activos |

## Ajuste de color a una capa ya impresa

`POST /api/color/fit` (intención `color`). Sobre la última foto de la mesa (`X-Mesa-Captura` debe ser la vigente).
Cuerpo: `[capa ya impresa (opcional)][imagen nueva]`, con `X-Mesa-Ref-Length` = bytes de la primera parte (0 si no hay);
máx. 8 MB en total. Devuelve `{mode, x, y, width, angle, ncc, confidence, note}`; no cambia ningún plan: la web rellena
centro, ancho y giro y calcula la vista previa, que se revisa y confirma como siempre.

- `referencia`: registro por correlación (FFT) + refinamiento de posición, escala y giro. Exige que las dos capas tengan
  la misma proporción (mismo lienzo).
- `rectangulo`: sin archivo; ajusta el contenido de la imagen al rectángulo de la tinta impresa. Siempre aproximado.
- `confidence` < 0,35: revisar a ojo. `POST /api/color/preview` acepta `X-Mesa-Giro` (grados, horario visto desde arriba;
  el ancho sigue siendo el de la imagen sin girar).
- La pieza se localiza en la vista cenital por el borde nítido de una región clara rectangular (las manchas de luz del LED
  no lo tienen); si no se distingue responde 422 «No distingo la pieza…». Si el registro por referencia no es fiable
  (`confidence` < 0,35) y el rectángulo sale mejor, devuelve `mode: "rectangulo"` y lo explica en `note`.
