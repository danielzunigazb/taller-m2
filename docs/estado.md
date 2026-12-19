# Estado

Última actualización: 19 de diciembre de 2026. «Verificado» = comprobado contra una M2 real; «simulado» = comprobado
sin hardware, con el transporte de pruebas o respuestas HTTP de prueba.

## Láser

| Función | Estado |
|---|---|
| Conexión y emparejamiento por USB (WiFi pide el botón de la máquina) | Verificado |
| Estado, tapa, temperatura, cabezal, trabajos, horas | Verificado |
| Cámaras `far`/`near`/`side`: captura y vista cenital rectificada | Verificado; la precisión depende de la zona de la mesa (ver abajo) |
| Vídeo en vivo H.264 (`media_stream`), una cámara a la vez (~22/29/11 fps mostrados) | Verificado en reposo |
| Vídeo en vivo **durante un trabajo** | Programado; **sin verificar** con láser real |
| Generación de G-code (vector y bitmap) y verificador de seguridad | Verificado |
| Enfoque, carga y cancelación desde la web | Verificado (sin emitir) |
| **Trabajo completo desde la web** (grabado de texto sobre papel, 18-dic-2026) | Verificado una vez; sus ajustes no se registraron (el registro nació después) |
| Pausar y reanudar desde la web con láser encendido | Verificado solo en simulación; pausa en reposo verificada por CLI |
| Corte de papel desde la web (2 × 2, 55 % / 35 mm/s, una pasada) | Verificado de punta a punta el 19-dic-2026: cuatro piezas; las pequeñas uniones de los bordes cedieron con un poco de fuerza. [Foto y flujo](flujos.md#dividir-una-hoja-en-cuatro) |
| Corte de papel (4 columnas × 2 filas, 55 % / 35 mm/s) y corte + grabado de pieza de madera de 3 mm | Verificado por CLI / app |
| Seguimiento con avance, ETA y animación | Simulado; el avance es una **estimación por tiempo** |

## Máquina y mantenimiento

| Función | Estado |
|---|---|
| Luces, XYZ, origen, bomba de aire, extractor, ventilador del cabezal | Órdenes verificadas; efecto físico de aire/extractor/ventilador sin confirmar |
| Luz de guía, medición de altura, calibración de vibración y giroscopio, contadores de limpieza, nombre, pitidos | Código y pantalla hechos. En la M2 real solo se verificaron los bloqueos sin confirmación (HTTP 409) y que nada se mueve; el efecto físico está **sin probar** |
| Elevador | Solo lectura de estado (`raiseKit_connected`); sin control |

## Editor y flujo

| Función | Estado |
|---|---|
| Inicio, pestañas (máx. 6), asistente foto → máscara → objetivo → material | Hecho; probado en navegador con la cámara real |
| Editor: formas, pluma Bézier, edición de nodos, reglas/guías, medición, esquinas redondeadas, texto, imágenes, SVG, capas, alineación, grupos, matrices y deshacer/rehacer | Implementado |
| Fuentes (incluida, sistema, subida), biblioteca de 16 formas, 5 plantillas, materiales de referencia | Hecho |
| Imágenes: pegar del portapapeles, recortar (con giro/reflejo), recortar a la máscara, brillo/contraste/invertir | Hecho; probado en navegador, sin láser |
| Exportar SVG/PNG/JPG y `.m2p`; guardado en el navegador | Hecho |
| Procesar: fases, vídeo con trazado, confirmación visual obligatoria, preparación | Flujo usado en M2 real. Verificado en navegador que vuelve a preparar el diseño actual tras terminar otro trabajo |
| División en el editor: máscara de cuatro bordes, cortes compartidos y extensión de extremos | Detección probada con fotos reales; geometría y límites probados en navegador. El operador confirmó en la M2 que las cuatro piezas de papel se separaron sin tirar al usar la extensión |
| Cierre de avisos e historial con fecha y hora local | Probado en navegador con avisos simulados, sondeo y recarga |

## Color (módulo de tinta HANYIN)

| Función | Estado |
|---|---|
| Calibración, subida y arranque de trabajo, medición de altura (error 0,15 mm), impresión de color real | Validado por CLI/app; ver [`PROCEDIMIENTO.md`](../estudio/tinta/PROCEDIMIENTO.md) |
| Módulo reconocido y lecturas reales (HANYIN, cartucho, tapa retirada, CMYK ≈ 99 %) | Verificado en la M2 real |
| Flujo web completo: vista previa, vídeo + confirmación, revisión, **medir y preparar**, **iniciar**, **parar** | Probado en simulación (servidor, interfaz y 8 casos de bloqueo) y **ejecutado con tinta real desde la web el 2026-12-19** (por WiFi, con el ayudante Wine): tres impresiones sobre una hoja A6, la última una capa de color registrada sobre otra |
| Generación de los datos de tinta desde la web | Por omisión, el generador nativo (fila siguiente). Con `XTOOL_INK_NATIVE=0`, el ayudante externo (`oracle/ink_job.py`, Wine): verificado en esta máquina (8 s, paquete idéntico en estructura al de las pruebas validadas) |
| Estimación de tiempo, pausa/reanudación | No disponibles para tinta |
| **Ajuste automático de una capa nueva a otra ya impresa** (`/api/color/fit`, `align.c`) | Probado con fotos reales de la M2: con el archivo de la capa 1 la encuentra (posición, escala y giro; confianza ≥ 0,9 en 1,4 s); sin archivo, aproximación por rectángulo (confianza ≤ 0,6). **Mide sobre la foto, que en el centro de la mesa muestra las cosas al 0,93 de su tamaño real** (ver abajo) |
| **Repetir la posición de la última capa impresa** (`/api/color/last`) | Probado: pone la capa siguiente exactamente encima usando las coordenadas de máquina de la anterior; no depende de la foto, pero exige que la hoja no se haya movido |
| Descubrimiento de la M2 por red y conexión desde la web (`/api/machine/discover`, `/connect`) | Probado con la M2 real por WiFi (la M2 **no** responde al multicast: se barre el puerto 28900 de la subred) |
| **Generador nativo en C** de los datos de tinta (`ink-native.c`) | **Implementado y probado sin máquina** (`XTOOL_INK_NATIVE=1`): `.bin`, `action`, `blank`, `config` y `info` idénticos byte a byte al prototipo Python y al formato de los paquetes reales; trabajo máximo (9256×4630) en ~5 s. **Validado imprimiendo el 2026-12-19** (dos capas sobre una hoja A6, preparar + medir en 32 s, 233 MB): la M2 acepta el paquete (`info` incluido), la tinta sale y la colocación es correcta. La primera prueba salió **en espejo vertical** (la M2 imprime de abajo arriba); corregido en `separate_row` y fijado con un test de orientación. El color de la segunda capa casó con el contorno de la primera en toda la hoja. **Es el valor por omisión** (`XTOOL_INK_NATIVE=0` vuelve al ayudante con Wine) |

### Generador de datos de tinta

El generador nativo realiza la conversión RGB→CMYK, el tramado y la colocación por boquillas en el formato que admite la M2.
La compilación y las pruebas no requieren el programa original ni sus tablas de color.

### Escala de la cámara en el centro de la mesa

Medido el 2026-12-19 imprimiendo en coordenadas de máquina (que son la regla real): una capa de 190 mm ordenados se ve en la
foto rectificada de **176,6 mm** (factor **0,93**, correlación 0,91). La hoja A6 (148 × 105 mm) sale de 136 × 98. La medición
coincide con otra referencia (disco de 38,5 mm visto de 35 mm). En cambio, la tira de
cartón de 353 mm de las pruebas de detección sí está verificada con un marcado real: el error es de la **zona central** y no un
factor global, así que no se ha tocado el modelo de cámara (afectaría al láser). Consecuencia: todo lo que se mide sobre la
foto en el centro (incluido el ajuste automático) sale ~7 % corto. Soluciones: imprimir la capa 2 con las mismas coordenadas de
máquina que la 1 (botón «Usar la posición de la última capa impresa») o, de fondo, calibrar un perfil radial imprimiendo una
rejilla de puntos en una hoja A4 y ajustando `cam_default_model`.

### Memoria del generador de tinta

El ayudante con Wine llega a ~960 MB con una capa de 190 × 95 mm (8976 × 4488 px a 1200 ppp) y el kernel lo mata si el equipo
tiene menos de ~1 GB disponible (ocurrió dos veces con 3,6 GB de RAM). El servidor ahora lo comprueba antes de empezar y lo
explica; el servicio tiene `OOMPolicy=continue` para sobrevivir si aun así lo matan. **El generador nativo usa 233 MB y 5,6 s
para la misma capa** (medido con la clave real del cabezal) y ya está validado imprimiendo: es la solución de fondo y ya es el valor por omisión.

## Pendiente respecto a xTool Studio

- Operaciones booleanas; contorno/offset; texto sobre curva; trazar imagen a vector.
- Varios lienzos por proyecto. (Recorte, pegar del portapapeles, brillo, contraste e invertir ya están.)
- Matriz de prueba de material (necesita varias potencias en un mismo trabajo).
- Rotatorio y elevador; marco (walk border); actualización de firmware; alta de red WiFi.
- Biblioteca de parámetros por material (Studio la trae; aquí solo hay referencias medidas).
- Varios objetos de modos distintos en un mismo archivo: hoy se ejecutan como trabajos separados, uno a uno.
- TLS con CA fijada, `.xs` (formato de proyecto de Studio), cabezales distintos del láser azul de 10 W.

## Limitaciones conocidas

- Solo xTool M2 (`JS002`), láser azul de 10 W calibrado, en plano y sin elevador.
- El TLS de la máquina no se verifica (CA privada de xTool sin fijar).
- El reconocimiento de superficie describe el tono; no identifica el material.
- Los ajustes de referencia (cartón, madera 3 mm, papel) son mediciones de una M2 concreta, no garantías.
- La foto rectificada muestra ~7 % más pequeño lo que está en el centro de la mesa (ver arriba): los ajustes calculados sobre la foto salen cortos hasta que se calibre la cámara.
- El generador de tinta con Wine necesita ~1 GB de memoria libre para una capa grande.
