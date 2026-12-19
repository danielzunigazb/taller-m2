# Estudio de la xTool M2 (JS002) desde Linux

Fuentes: ingeniería inversa de xTool Studio 1.12.8 (código del cliente y extensión JS002), lecturas y pruebas
contra la máquina real de este proyecto, y comparación con el motor de G-code original. Cada afirmación lleva su
estado: **[V]** verificada en la máquina, **[L]** leída de la máquina sin actuar, **[D]** documentada en el código
original pero sin probar, **[?]** desconocida o hipótesis.

## 1. Identidad y firmware
- Modelo `JS002`, "xTool M2". Firmware 40.141.015.01.ht02 (compilado 2026-12-07). Módulos MotionController y
  LaserController 0.13.1 (boot 0.2.4). **[L]**
- Cabezal: láser azul 10 W (`LASER_BLUE_10W`, `typeId 10`), fabricante "TO", vertical, sin compensación de offset
  (Kx/Ky/Nx/Ny = 0). **[L]** Código interno de cabezal para el G-code: 1. **[V]**
- Acumulados de la máquina: trabajos, horas de láser, tiempos (ver `/v1/project/process/statistics`). **[L]**
- Se reinicia/re-enumera por USB y tarda unos 10-40 s en estar lista (`Initial` + homing, luego `Idle`). **[V]**

## 2. Conexiones
| Vía | Estado |
|---|---|
| USB (red RNDIS `339b:108a`, host 172.25.3.2 / máquina 172.25.3.1) | **[V]** autoriza sin botón |
| WiFi (misma API, puerto 28900) | **[V]** conecta; **exige pulsar el botón físico** (código 406, consulta `/v1/user/auth-status`, 410 si no se pulsa en ~20 s) |
| Descubrimiento multicast `224.0.1.77:20000` | **[?]** sin respuesta en las pruebas; se usa la IP directa |
| SSH (puerto 22) | abierto; no se ha usado ni se recomienda |
- Protocolo: WebSocket sobre TLS 1.2 con CA privada de xTool (`/websocket?id=<uuid>&function=instruction|file_stream|media_stream`,
  mismo `id` en los tres canales). Tramas `BA BE | len(3) | tipo | crc16 | crc16 cabecera | payload`, CRC-16/ARC. **[V]**
  Detalle en `xtool/PROTOCOL.md`.
- El cliente oficial envía una clave fija (`mk-guest` + clave base64) en el emparejamiento; la sesión devuelve un token de 32 hex
  que se puede reutilizar (la app lo guarda con permisos 0600). **[V]**
- Pendiente de seguridad: el certificado de la máquina **no se verifica** todavía (hay que fijar la CA). **[?]**

## 3. Estados y ciclo de un trabajo
`Initial` (arranque/homing) → `Idle` → (subir G-code + parámetros) → `WorkReady` → `START` → `WorkPlay` → `Idle`. **[V]**
- Cancelar: `POST /v1/project/device/control {action:"CANCEL"}` vuelve a `Idle` desde `WorkReady` y detiene `WorkPlay`. **[V]**
- Con un trabajo ya cargado (`WorkReady`), subir parámetros da `500`; hay que cancelar antes. **[V]**
- `WorkReady` con trabajo cargado puede arrancar con el botón físico de la máquina (comportamiento habitual de xTool): no dejar
  trabajos pendientes. **[D]**
- Sin pitidos propios del protocolo: `beepEnable: true` en la configuración. Los pitidos cada ~2 s coincidían con mi vigilancia que
  abría una conexión nueva por consulta; con una sola sesión (`xtool monitor` y la app) debería desaparecer. **[?]**

## 4. Geometría y cámaras
- Mesa de trabajo 432 × 339 mm; origen arriba-izquierda, X→derecha, Y→abajo (sin giro ni espejo respecto a la cámara). **[V]**
- Tres cámaras: `far` 2592×1944 (nv12, 15 fps), `near` 1600×1200 (jpeg, 30 fps, en el cabezal), `side` 1280×720 (10 fps). **[L/V]**
  Captura: `POST /v1/platform/camera/snap {name}` → fichero → descarga por `file_stream` (filetype 5) con MD5. **[V]**
- Luces de relleno `far/near/left/right` (0-100). **[V]**
- La máquina entrega los intrínsecos de la cámara (`/v1/platform/camera/calibration/params {name}`), modelo racional de OpenCV. **[V]**
  `side` devuelve los mismos valores que `far` (no es una calibración propia). **[L]**
- Conversión píxel↔mm de la mesa: intrínsecos + centro y escala medidos con un trazo de posición conocida. Precisión medida contra
  un marcado real: **0,2-0,5 mm**. **[V]**
- Vista cenital: la app rectifica la foto a milímetros (2,5 px/mm) y superpone la forma detectada. **[V]**
- Detección de material: umbral bajo sobre la rejilla negra, relleno de huecos, rectángulo de menor área, bordes por percentil de los
  tramos centrales. Probado con 6 fotos reales (tira de 341×75 mm, cartón pequeño, mesa vacía → rechaza). **[V]**
- El cabezal parado se coloca en el origen y no tapa la zona central; el cabezal sí aparece en la foto si se deja en otro punto. **[V]**

## 5. Movimiento y periféricos
| Función | Ruta | Estado |
|---|---|---|
| Posición | `GET /v1/project/device/coordinate` | **[V]** |
| Ir a coordenada (láser apagado) | `POST /v1/project/control/absolute-move {coor:{x,y,z}, speed}` + aviso `move/finish` | **[V]** 1,9 s a 6000 mm/min |
| Origen | `POST /v1/project/control/home?axis=ALL|Z` + aviso `go-home/result` | **[V]** ALL, ~9 s |
| Bomba de aire | `POST .../airPump-control {speed}` | orden aceptada **[V]**; efecto físico sin confirmar |
| Extractor de humo | `POST .../smokeFan-control {speed}` | orden aceptada **[V]**; efecto físico sin confirmar |
| Ventilador del cabezal | `POST /v1/project/laser-head/fan-control {open}` | orden aceptada **[V]** |
| Ajustes | `PUT /v1/platform/device/config {clave:valor}` | forma verificada con `beepEnable` sin cambiar el valor |
| Tapa | `GET .../peripheral/lid` | **[V]** (el cabezal no se mueve con la tapa abierta: lo exige la app) |
| Bandeja/elevador | `GET .../peripheral/pallet` | **[L]** elevador no conectado |
| Medir distancia | `POST /v1/project/measure/control {enable}` + `POST .../measure/execute` + aviso `/v1/project/device/measure` | **[V]** devuelve `distance` ≈ 22,2 mm; casi igual sobre mesa vacía (22,25) y sobre madera de 3 mm (22,23), así que es una lectura en punto fijo y no la altura de la pieza |
| Luz de guía | `POST /v1/project/laser-head/weak-laser {enable}` | **[V]** punto rojo visible en la cámara `near`; apagado confirmado |
| Limpieza de cabezal, giroscopio, vibración, calibraciones | varias | **[D]** |
| Firmware | `/v1/platform/device/upgrade`, `/v1/parts/firmware/upgrade` | **[D]** no se prueba |

## 6. Formato de trabajo (G-code del M2)
- Texto plano, dialecto con marcadores `# JS002 HEAD|VECTOR HEAD|BITMAP HEAD|END`, líneas `G0X..Y..` (traslado, láser apagado) y
  `G1X..Y..S..F..` (S potencia 0-1000, F mm/min; S y F solo en la primera línea de cada trazo). **[V]**
- Cabecera de elemento (plano, azul 10 W): `M1001 S1P0B<n>` (grabado) / `A<n>` (corte), `M1002 S0P<0|1|2>A<aire×10>`, `M32 X1000Y1000`. **[V]**
  Cola: `G1 Z0 F1200 S0` y `G1 X0 Y0 U0 F18000`.
- Subida: `PUT /v1/filetransfer/upload` + ventanas `FILE_REQUEST`/`FILE_DATA` (offset de 5 bytes, hasta 5 MB) y confirmación `finish` por el canal principal; luego
  `PUT /v1/project/process/parameter {taskID,filetype:"TXT",filename:"gcode.txt",mode:"MOTOR",type:"PROCESS",workhead:"BLUE_10W",processMode:"PLANE",thickness,raiseKit:false}`. **[V]**
- El generador original es `path_planning.genGCodeSync` (DLL de Windows) a partir de un `laser_manifest.json`. El generador en C de este
  proyecto coincide con él en trabajos vectoriales: misma longitud, desviación máxima 0,004 mm, cabeceras idénticas. **[V]**
- **No** cubierto: rellenos, bitmaps, cilindro (rotary), superficies, impresión de tinta. **[?]**
- Tiempo real de un trabajo > estimación ingenua: 5,6 m de trazo en miles de tramos cortos tardó ~5 min en vez de 2,6 (aceleración). **[V]**

## 7. Parámetros medidos en cartón (≈1 mm, color kraft claro)
| Operación | Ajuste | Resultado |
|---|---|---|
| Marcado | 15 % · 50 mm/s | muy tenue |
| Marcado | 30 % · 40 mm/s | nítido, buen contraste (4 mandalas) |
| Corte | 80 % · 8 mm/s · 1 pasada | solo chamusca, no atraviesa |
| Corte | 100 % · 5 mm/s · 2 pasadas | atraviesa (rectángulo y 4 discos) |
Aire asistido al 100 % en corte. Foco con grosor declarado 1,0 mm: suficiente en estas pruebas. **[V]**

## 8. Seguridad y fallos reales encontrados
1. Un comentario fusionado con el primer movimiento habría encendido el láser desde el origen. Lo detecta el verificador (`gcode_lint`).
2. Reposicionar el material entre medir y grabar descoloca el trabajo. La app guarda una huella de la mesa al preparar y la compara
   al iniciar (umbral 4 %; 0,02 con el mismo material, ≥0,07 si se mueve o falta).
3. Una pasada lanzada sin recomprobar la posición tras tocar el cartón cayó desplazada.
4. Leer fotos a ojo dio un falso «cortó»: se exige comprobación física del usuario.
5. Siempre: reposo, tapa cerrada, usuario delante, parar = abrir tapa o `CANCEL`.

## 9. Lo que sigue sin cubrir (para llegar al 100 %)

El proyecto ya admite bitmaps, medición de altura, vídeo en vivo, impresión de tinta y varios mandos de mantenimiento.
Para ver qué está comprobado en la máquina y qué sigue pendiente, consulta [Estado](docs/estado.md).

## Anexo: rutas
Catálogo de 103 rutas del cliente en `xtool/routes.txt`; comandos del M2 en `xtool/commands-js002.txt`.
