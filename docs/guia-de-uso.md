# Guía de uso

La interfaz funciona en local y está disponible en español e inglés. Pensada para pantalla completa de escritorio
(botón **Pantalla completa**; `Esc` sale).

Si prefieres ver primero las pantallas, empieza por [Flujos ilustrados](flujos.md). Elige **Español** o **English**
en la cabecera; el navegador recuerda la elección. Al cambiar se recarga la interfaz. Hazlo antes de preparar un trabajo.

## 1. Estructura de la app

- **Inicio**: *Nuevo proyecto*, *Abrir archivo* (SVG, PNG, JPG o un `.m2p`), *Dividir una hoja*, *Estado de la máquina*,
  plantillas y proyectos guardados.
- **Pestañas de proyecto** (máximo 6): **Inicio**, una por proyecto y un **+**. Doble clic renombra; la **×** elimina
  el proyecto y su contenido. Un punto rojo que late marca el proyecto con un trabajo láser activo.
- **Máquina / Control / Mantenimiento**: a la derecha de la cabecera, fuera del flujo de proyectos.
- **Barra de trabajo**: aparece en cualquier pantalla cuando hay un trabajo (estado, avance, **Ver trabajo**, **Iniciar láser**,
  **Pausar**, **Reanudar**, **Parar**).

Los proyectos se guardan en **IndexedDB en tu navegador**, sin cuenta ni sincronización entre equipos. Si dos pestañas
editan el mismo proyecto, la segunda en guardar recibe un aviso y puede exportar sus cambios como `.m2p`. El mismo
formato sirve para copiar los proyectos a otro equipo.

## 2. Nuevo proyecto (asistente)

1. **Foto de la mesa.** Coloca la pieza, cierra la tapa y pulsa *Tomar foto*. Se enciende la luz un momento; no se mueve nada.
2. **Superficie.** El servidor propone una máscara (esquinas amarillas). Arrástralas hasta cubrir exactamente tu pieza o
   márcalas tú. Solo describe el tono (clara, media, oscura, cálida): **no sabe de qué material es** y puede fallar con reflejos.
3. **Objetivo.** Grabar, cortar, grabar y cortar, o imprimir a color. Las opciones se desactivan según el cabezal instalado
   (el láser no imprime; el módulo de color no corta) y una opción sale marcada como *Recomendado* con sus motivos.
4. **Material.** Referencias del objetivo elegido. Son valores medidos en esta M2, no garantías: **prueba en un sobrante**.
5. **Editor**, con tu foto, la máscara y los ajustes cargados. *Empezar sin foto* abre un lienzo vacío.

## 3. Editor

Lienzo de 432 × 339 mm con cuadrícula de 10 mm, imán a bordes y centros, zoom con rueda y desplazamiento con
`Espacio`+arrastrar o botón central.

| Herramienta | Atajo | Notas |
|---|---|---|
| Seleccionar | `V` | `Mayús` suma; arrastrar en vacío selecciona por caja |
| Rectángulo / Círculo | `R` / `C` | `Mayús` = cuadrado / círculo perfecto; radio de esquina en propiedades |
| Rect. redondeado | `Q` | Como el rectángulo, con radio de esquina ajustable |
| Línea | `L` | `Mayús` fuerza ángulos de 15°; longitud y ángulo exactos en Propiedades |
| Polígono / Estrella | `G` / `S` | Lados o puntas y profundidad en propiedades |
| Pluma | `P` | Clic = punto recto; clic y arrastre = curva de Bézier; doble clic o `Intro` termina; clic en el primero cierra; `Esc` cancela |
| Nodos | `A` (o doble clic en la forma) | Mover nodos y asas, clic en el trazo añade un nodo, doble clic en un nodo alterna esquina/curva, `Supr` lo borra. Convierte rectángulos, círculos y polígonos en trazos editables |
| Medir | `M` | Distancia, ángulo y Δx/Δy entre dos puntos; `Mayús` fuerza 15° |
| Texto | `T` | Varias líneas; fuente, tamaño, espaciado y negrita |
| Imagen | `Ctrl+I` | PNG, JPG, GIF, BMP, WEBP; también arrastrar y soltar |
| Formas… | — | 16 formas listas (corazón, engranaje, llavero, placa con agujeros…) |

Otros atajos: `Ctrl+Z` / `Ctrl+Mayús+Z` deshacer/rehacer, `Ctrl+C/X/V/A` (`Ctrl+V` también pega imágenes), `Ctrl+G` / `Ctrl+Mayús+G` agrupar,
`Ctrl+]` / `Ctrl+[` ordenar, `Ctrl+Alt+L` / `Ctrl+Alt+H` bloquear/ocultar, `Ctrl+Mayús+L/R/E/T/M` alinear,
`Ctrl+;` imán, `Ctrl+R` reglas, flechas mueven 1 mm (`Mayús` 10 mm), `Supr` elimina.

**Reglas y guías:** reglas en mm arriba y a la izquierda; arrastra desde una regla para sacar una guía (y de vuelta para quitarla). Con el imán activo, dibujar, mover y medir se pega a guías, bordes de la superficie y de otros objetos; `Alt` lo desactiva un momento.

**Dividir en piezas** (Propiedades): elige la zona (selección, superficie reconocida, medidas manuales o lienzo) y comprueba las medidas con **Mostrar vista previa**. Para dividir una hoja en cuatro, usa 2 columnas × 2 filas, **Cortes compartidos**, margen 0 y deja desmarcado **Cortar el contorno**. **Añadir cortes** crea solo las dos líneas centrales. Sobre una superficie de cuatro esquinas, los cortes compartidos siguen la máscara aunque la hoja esté girada; ajusta las esquinas a los bordes reales en la foto. Las piezas con contorno propio siguen usando el rectángulo que abarca la superficie.

**Ajustar a la superficie** escala y centra el diseño sin deformarlo. **Redondear esquinas** funciona en polígonos, estrellas y trazos.

Si la hoja queda unida solo en los bordes, **Extender cada extremo (mm)** alarga los cortes compartidos sin cambiar el tamaño ni la posición de las piezas. Está disponible con margen 0 y sin cortar el contorno. La vista previa marca la extensión en amarillo y el editor no añade trazos si la extensión sale de la mesa.

**Propiedades:** X, Y, ancho, alto (con proporción), giro, reflejar, alinear, distribuir, ordenar, agrupar,
duplicar, **matriz** de cuadrícula y circular (máx. 400 objetos). **Capas:** nombre, visible/oculto, bloqueado.
**Operación por objeto:** cortar, grabar o color, con potencia, rapidez y pasadas y un selector de materiales
(de referencia o guardados por ti).

**Imágenes:** además de importarlas (`Ctrl+I`, arrastrar y soltar) puedes **pegarlas** desde el portapapeles (`Ctrl+V`; una captura
o una imagen copiada del navegador). Si hay máscara, entran centradas y dentro de ella. Con una imagen seleccionada:

- **Recortar…** muestra la imagen completa atenuada con un rectángulo editable: arrastra los bordes o las esquinas, o arrastra
  dentro para moverlo. `Intro` aplica, `Esc` cancela, *Restablecer* recupera todo. Funciona con giro y reflejo, y se
  puede deshacer. **Quitar recorte** vuelve a la imagen completa (el recorte no destruye la imagen original).
- **Recortar a la máscara** (casilla): lo que quede fuera de la máscara de la superficie se oculta y **no se graba**, aunque la
  imagen sobresalga. El aviso de «sale de la superficie» deja de aplicarse a esa imagen.

- **Brillo, contraste e invertir** (sliders y casilla; *Restablecer ajustes* los quita). *Invertir* hace que lo claro sea lo que se
  graba. La vista del editor y el archivo que se procesa usan la misma fórmula, así que lo que ves es lo que se manda al
  grabado con umbral o difuminado.

Los recortes y los ajustes se respetan al **procesar**. Al exportar SVG/PNG/JPG se respeta el recorte rectangular, pero no el recorte a la
máscara.

**Mezcla Cámara ↔ Resultado:** el deslizador mezcla tu foto con una simulación aproximada (tono del material, grabado
oscurecido, cortes marcados). Es orientativa. Si un objeto sale de la máscara, el editor lo avisa.

**Exportar:** SVG, PNG, JPG (resolución a elegir) y proyecto `.m2p`. *Guardar como* duplica el proyecto.

**Fuentes:** Overpass (incluida), genéricas del sistema, las instaladas en tu equipo (*Fuentes del sistema…*, solo
navegadores con `queryLocalFonts`) o un `.ttf/.otf/.woff/.woff2` subido (máx. 8 MB, se guarda en el navegador).
El texto se **graba como imagen**; no se corta como vector.

## 4. Procesar

*Procesar* convierte el proyecto en **trabajos**: los trazos del mismo modo y ajustes se agrupan en un trabajo; cada imagen
o texto es otro. Orden: **grabar → color → cortar**, para que la pieza no se suelte antes de grabarla. Elige el trabajo en
*Trabajo del proyecto* y repite el flujo con cada uno. Al volver a pulsar **Procesar** en el editor, la pantalla prepara
el diseño actual. Para consultar el aviso de un trabajo anterior, abre **Notificaciones**.

1. **Tomar foto** y **Calcular trazado** (se valida: ajustes dentro de rango y todo dentro de la mesa).
2. **Ver en vivo con mi diseño**: vídeo de la cámara de mesa corregido a milímetros con el trazado encima.
3. Marca **«Lo comparé yo con el vídeo en vivo y el diseño coincide con mi pieza»**. Solo se habilita tras ver el vídeo con
   el trazado calculado.
4. **Comprobar con otra foto**: el servidor compara la escena con la anterior y avisa si algo se movió. Es una protección
   extra, **nunca la decisión**.
5. Marca **«Estoy frente a la M2»** y pulsa **Medir y preparar**: el cabezal baja, mide el enfoque y carga el trabajo
   con el **láser apagado**. Una preparación de más de 3 minutos ya no se puede iniciar.
6. **Iniciar láser** (otra confirmación; vuelve a verificar tapa, cabezal y material). **Pausar**, **Reanudar** y **Parar**
   usan la misma sesión.

Límites actuales: solo el láser azul de 10 W calibrado, en plano y sin elevador; corte 1–100 %, grabado/marca 1–60 %,
rapidez de 3 mm/s (corte) u 8 mm/s (grabado) a 100 mm/s, hasta 10 pasadas, grosor 0–30 mm.

### Seguimiento

La M2 **no informa de su avance**: el porcentaje, el tiempo restante y la posición de la mira se **calculan por tiempo** a
partir de la duración estimada. Úsalos como guía y mira la pieza. Puedes salir a Mantenimiento y volver: pulsar la pestaña
de tu proyecto te lleva al seguimiento. Mientras haya un trabajo activo no se puede abrir otro proyecto. Al recargar,
el navegador recupera el tiempo y la estimación que tenía guardados para ese trabajo, pero pierde la vista animada del trazado.

## 5. Imprimir a color

Con el módulo HANYIN (`PRINT`) instalado y **sin panel de rejilla** (la pieza apoyada directamente en la placa de la mesa).
El flujo es el mismo que el del láser, con los mismos bloqueos:

1. En el editor, pon la imagen con la operación **Color** (o elige *Imprimir a color* en Procesar). Solo PNG/JPG.
2. **Tomar foto**, indica el centro de la imagen sobre ella y *Vista previa de color*. El blanco deja ver el material; la
   pantalla no es una prueba de color.
3. El panel comprueba el módulo: cabezal HANYIN, cartucho presente, tapa retirada, cuatro canales CMYK ≥ 3 %, calibración y
   que el diseño cabe en el recorrido del módulo. Si falta algo lo dice.
4. **Ver en vivo con mi diseño**, marca que coincide con tu pieza y **Comprobar con otra foto**.
5. Marca **«Estoy frente a la M2…, la tapa del cartucho está retirada y la pieza está plana»** y pulsa
   **Medir y preparar la impresión**. El cabezal mide la altura sobre el **centro de la pieza** (con el desplazamiento
   calibrado del módulo, sin tinta ni láser), se generan los datos de tinta (unos segundos), se envían y el trabajo queda
   listo. La M2 no ha expulsado tinta todavía.
6. **Iniciar impresión** (otra confirmación; vuelve a comprobar módulo, tapa, pieza y escena). **Parar** siempre está arriba.
   Una impresión de tinta **no se pausa**. No hay estimación de tiempo: solo el transcurrido.

Parámetros fijos medidos en esta M2: RGB 8 bits, 1200 ppp, escala 1,0, 150 mm/s, pre‑expulsión, tapa de cartucho manual.
Altura de impresión = `min(distancia medida, 31,5) − 2,5 mm`. Detalle en [`estudio/tinta/PROCEDIMIENTO.md`](../estudio/tinta/PROCEDIMIENTO.md).

### Imprimir una segunda capa encima de otra

Para poner una capa de color sobre otra que ya está impresa en la hoja (sin mover la hoja entre las dos):

- **Mismas coordenadas (lo más exacto):** si la capa anterior la imprimió esta misma M2, elige la imagen nueva (el mismo
  lienzo que la anterior) y pulsa **Usar la posición de la última capa impresa** (bloque «Ajustar a lo ya impreso»). Copia
  centro, ancho y giro de la última impresión y calcula la vista previa. No depende de la foto; solo vale si la hoja no se ha
  movido. Haz la comprobación habitual con otra foto: el contorno debe seguir coincidiendo.
- **Ajuste con la foto:** con la capa impresa a la vista, **Tomar foto**, elige la imagen nueva y, si la tienes, sube en
  «Capa ya impresa» el archivo de la primera capa (mismo lienzo). **Ajustar a la capa impresa** la busca en la foto y rellena
  centro, ancho y giro con una confianza: por debajo de 35 % te avisa en rojo; revisa la vista previa. Sin archivo ajusta al
  rectángulo de la tinta (aproximado, ≤ 60 %). **Limitación:** en el centro de la mesa la foto muestra las cosas ~7 % más
  pequeñas, así que este ajuste deja la capa nueva algo corta; úsalo para localizar y corrige el ancho (÷ 0,93) o usa el
  método anterior.
- El campo **Giro** (grados, positivo = horario visto desde arriba) rota la imagen antes de calcular.

**Generador de datos de tinta:** por omisión es el **nativo** en C (`ink-native.c`): no necesita Wine, ImageMagick ni el programa
original, tarda unos segundos y usa ~250 MB (con Wine, minutos y ~1 GB). Validado imprimiendo el 2026-12-19: orientación,
colocación y color correctos. Si hiciera falta el generador del programa original, arranca con `XTOOL_INK_NATIVE=0`: entonces usa
el **ayudante externo** `oracle/ink_job.py` (Wine + ImageMagick), que se busca en `$XTOOL_INK_HELPER`, `../oracle/ink_job.py`,
`oracle/ink_job.py` o `../../oracle/ink_job.py`; sin él, la web te lo dice y no mide nada. Un `XTOOL_INK_HELPER` válido también
se respeta si `XTOOL_INK_NATIVE` no está definida.

*Solo guardar un borrador (no imprime)* comprueba el cartucho y toma una foto. Puedes descargar el PNG RGB8 y un JSON
con la colocación sin medir la altura ni cargar un trabajo.

## 6. Dividir una hoja

**Inicio → Dividir una hoja** abre el flujo rápido. Marca las cuatro esquinas sobre la foto, elige columnas y filas y
pulsa **Revisar trabajo** para generar líneas interiores sin margen de descarte. Si quieres editar los trazos,
previsualizar la división o ajustar la extensión en los extremos, usa **Dividir en piezas** en el editor.
Ver [el ejemplo ilustrado de 2 × 2](flujos.md#dividir-una-hoja-en-cuatro).

## 7. Máquina, Control y Mantenimiento

- **Máquina:** estado, tapa, cabezal, firmware, temperatura o niveles de tinta, elevador (solo lectura), tres cámaras con
  captura y **vídeo en vivo H.264** (una cámara a la vez), iluminación.
- **Control:** posición XYZ, mover XY 1/5/10 mm, origen de Z o de todos los ejes, bomba de aire, extractor y ventilador del
  cabezal. Exige reposo y tapa cerrada; para XY, una lectura válida de Z.
- **Mantenimiento:** luz de guía (se apaga sola a los 30 s), medición en la posición actual, calibración de vibración (con
  parada) y de giroscopio, contadores de limpieza, nombre y pitidos. Lo que emite luz o puede mover el cabezal pide
  confirmación.

## 8. Notificaciones y registro de trabajos

**Notificaciones**, en la barra superior, muestra los últimos 200 avisos que recibió Taller M2 en este navegador,
con fecha y hora local. **Cerrar aviso** lo oculta sin quitarlo del historial. Los controles necesarios para detener
un trabajo en curso siguen visibles. Si abres otro navegador o borras los datos del sitio, ese historial no estará disponible allí.

Cada cambio de fase añade una línea JSON a `~/.local/state/xtool/jobs.jsonl` (o `$XTOOL_JOB_LOG`; `off` lo desactiva):
hora, plan, fase, modo, potencia, rapidez, pasadas, grosor, duración estimada, centro, distancia medida y mensaje.
Sirve para citar qué se ejecutó.

```sh
jq -c '{hora,plan,fase,modo,potencia_pct,rapidez_mm_s,pasadas}' ~/.local/state/xtool/jobs.jsonl
```

## 9. Solución de problemas

| Síntoma | Causa probable y qué hacer |
|---|---|
| «No pude confirmar la carga» | La M2 puede haber cargado el trabajo igualmente. No reintentes a ciegas: comprueba la M2 y pulsa **Parar** |
| El vídeo no abre | Otra sesión tiene la cámara (otra pestaña, otra app). Cierra el vídeo allí o arranca con `--stop-live` |
| «La M2 debe estar en reposo» | Hay un trabajo, un homing o un movimiento en curso. Espera o **Parar** |
| «Hay un trabajo láser activo…» al abrir otro proyecto | Termina o para el trabajo; volver a *su* proyecto sí está permitido |
| Material «cambio» en la revisión | Algo se movió entre fotos: vuelve a colocar el diseño y repite la comprobación |
| La M2 informó que terminó pero las piezas siguen unidas en los bordes | Comprueba la pieza y compara los extremos con los bordes en la foto; en **Dividir en piezas** puedes ajustar **Extender cada extremo** para la próxima hoja |
| No sale la opción de color | No se ve el módulo `PRINT`; con el láser instalado el color está bloqueado a propósito |
| «Hay poca memoria libre… el generador de tinta necesita unos N MB» | Solo con `XTOOL_INK_NATIVE=0`: el ayudante con Wine necesita ~1 GB libres para una capa grande. Cierra el navegador u otras apps pesadas y vuelve a preparar, o quita esa variable para usar el generador nativo (~250 MB) |
| «No distingo la pieza sobre la mesa» (al ajustar) | La detección no encontró la hoja con borde nítido: toma otra foto con la pieza bien iluminada y sin tapar |
| Ajuste «por rectángulo» tras dar un archivo de referencia | El registro con la capa no fue fiable (se explica en la nota): comprueba que el archivo es el digital de la capa (no una foto) y que tiene el mismo lienzo que la imagen nueva |
| Tras reiniciar el servicio la web no conecta con la M2 | Vuelve a la conexión USB por omisión: en *Máquina → Conexión* busca la M2 y conéctala por WiFi (o arranca con `--connect <IP>`) |
| El navegador no deja usar fuentes del sistema | Falta `queryLocalFonts`; sube un archivo de fuente |
