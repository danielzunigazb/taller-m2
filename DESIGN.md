# Diseño de Taller M2

La [interfaz web local](#interfaz-web-local) es la principal. Sus pantallas se ven en
[Flujos ilustrados](docs/flujos.md). El primer sistema visual, descrito a continuación, corresponde a la
app SDL3/Nuklear de referencia (`xtool/src/gui/`): señalética de carretera aplicada a una herramienta de taller.

## Idea
Cada tarea es un panel de señal con su pictograma y un destino en lenguaje llano. El estado de la máquina
es una **placa** grande legible desde lejos. Lo peligroso nunca usa el color de "listo".

## Color
| Rol | Valor | Uso |
|---|---|---|
| Azul informativo | `#0E4C92` | Carril lateral, selección, filetes de sección |
| Azul profundo | `#093870` | Destinos no seleccionados del carril |
| Blanco | `#FFFFFF` | Paneles de trabajo, cabecera, texto sobre azul/verde |
| Gris frío | `#E9EDF1` | Fondo de trabajo |
| Tinta | `#14202E` | Texto sobre claro |
| Texto atenuado | `#4A5868` | Ayudas y etiquetas (≥ 7:1 sobre blanco) |
| Verde | `#0B7A45` | Solo "LISTA" |
| Amarillo de obras | `#F4C20D` | Aviso (TRABAJANDO, TAPA ABIERTA) y la **única** acción principal de cada pantalla |
| Rojo | `#D4202A` | Solo PARADA / error |
| Gris señal | `#5B6B7C` | SIN CONEXIÓN |

Estrategia de color: Committed en el carril (azul), Restrained en el área de trabajo; el color de estado
ocupa la placa entera, no acentos sueltos.

## Tipografía
**Overpass** (OFL, `xtool/assets/fonts/`), rotulación tipo autopista. Regular 17, SemiBold 17, Bold 19,
Bold 24 (palabras de placa), Bold 30 (títulos), Regular 15 (ayudas). Glifos alineados a píxel
(sin sobremuestreo) para espaciado uniforme.

## Componentes
- **Placa**: panel de color, esquinas 14, filete interior blanco 2 px a 5 px del borde (la firma).
- **Destino** del carril: 76 px, esquinas 12; seleccionado = blanco con texto azul y filete interior.
- **Panel**: blanco, esquinas 14, borde 1,5 px gris frío. Sin sombras. Sin paneles anidados.
- **Botón**: esquinas 8, 52-56 px; primario amarillo, secundario blanco con borde; estados hover, pulsado, desactivado.
- **Interruptor**: pastilla con pista y pomo dibujados; encendido = azul.
- **Deslizador**: barra 8 px, pomo 24 px, azul; inscrito dentro del panel.
- **Pictogramas**: dibujados con primitivas (trazo uniforme `s/12`, mínimo 1,8 px). Sin emoji ni glifos Unicode.

## Estados de la placa
SIN CONEXIÓN (gris, enchufe tachado) · LISTA (verde, check) · TRABAJANDO (amarillo, triángulo de peligro) ·
TAPA ABIERTA (amarillo, tapa) · PARADA (rojo, prohibido).

## Reglas
- Una sola acción amarilla por pantalla.
- Texto mínimo 15 px, objetivos de clic ≥ 50 px de alto.
- Mensajes en español llano; los errores dicen qué pasó y qué hacer.
- Sin movimiento decorativo.

## Pendiente de revisión
No se ha ejecutado la revisión formal de cierre (finish review) ni se han probado todos los estados en pantalla
(PARADA, TRABAJANDO y TAPA ABIERTA solo existen en código, sin verificar visualmente). El foco de teclado no
está diseñado: Nuklear no gestiona navegación por foco.

## Interfaz web local

La foto cenital es el área de trabajo. La cabecera lleva una marca azul compacta
y el progreso Alinear / Revisar; el inspector lateral agrupa división, medidas
y la única acción amarilla. En estrecho, el inspector baja debajo de la foto.

- **Tipografía:** Overpass local, titulares compactos y cifras tabulares.
- **Superficies:** página gris fría `#F3F5F7`, paneles blancos con borde `#D9DFE5`,
  fotografía sobre fondo de mesa `#1C2836`.
- **Alineación:** cuatro puntos azules, límite punteado y líneas interiores
  cian con un trazo oscuro debajo para que sean legibles sobre material claro y oscuro.
- **Revisión:** confirmación en el inspector, sobre una captura nueva. Al detectar
  movimiento se retira el trazado hasta marcar de nuevo las esquinas.
- **Referencia:** la retícula y los filetes toman la disciplina de Geist; el
  lienzo dominante y el inspector siguen la jerarquía de las herramientas de Apple.

**Máquina** conserva la misma estructura: imagen a la izquierda, lecturas a la
derecha. La cámara seleccionada se identifica por su nombre y su estado de
selección. Las lecturas indican cuándo se actualizaron y pueden quedar sin dato
si el cabezal o la M2 no responden.
El visor distingue la foto tomada del vídeo en vivo e indica la frecuencia
real de presentación al pie. Cerrar vídeo devuelve la última foto sin
confundirla con una imagen en directo.

**Procesar** usa el mismo lienzo para el fondo de cámara y el trazado calculado.
La mira amarilla indica el centro ajustable y las líneas cian representan
segmentos con láser; no son una miniatura del archivo original. El inspector
solo ofrece parámetros de imagen cuando el dibujo es PNG/JPG y distingue el
cálculo del trazado de la comprobación con una foto nueva.
En color, la imagen se superpone al material sin sustituir el fondo con un
rectángulo blanco. El inspector separa la vista previa de la revisión de la
pieza y del borrador descargable; los ajustes y mandos del láser no aparecen
en la operación de color.

**Control** separa Cabezal de Ventilación y aire. La posición y el bloqueo
se leen encima de ambos paneles. Los movimientos requieren una confirmación
de presencia en la pantalla; cada mando aplica un único movimiento o ajuste.

La vista de escritorio prioriza la altura disponible en pantalla completa.
Durante un trabajo, la barra fija muestra el estado y los ajustes enviados
sin depender de la pantalla activa. **Parar** es la única acción roja.
El inspector de Procesar permite desplazar los ajustes por separado de la
foto; el editor queda bloqueado mientras se opera el trabajo fijado.

**Mantenimiento** agrupa cabezal y calibración, limpieza y preferencias.
El diálogo de confirmación explica el efecto concreto antes de actuar;
una barra superior conserva Apagar guía y Detener calibración al navegar.
El resultado distingue lo que confirmó la máquina de lo que sigue sin
confirmar.

**Editor** mantiene las herramientas y las reglas junto al lienzo y permite
desplazar el inspector internamente. En la división, el cian indica las líneas
y el amarillo marca solo los extremos añadidos más allá de la zona.

**Notificaciones** presenta fecha, hora, origen y mensaje en orden reciente.
El cierre de un aviso no cambia los mandos disponibles durante un trabajo.
