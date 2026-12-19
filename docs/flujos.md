# Flujos ilustrados de Taller M2

[Inicio](#inicio-y-proyectos) · [Dividir una hoja](#dividir-una-hoja-en-cuatro) ·
[Procesar](#procesar-en-la-m2) · [Color](#imprimir-a-color) · [Notificaciones](#notificaciones)

Las capturas de la interfaz usan datos simulados. La foto de la hoja cortada es de la M2 real.
Para todos los mandos y atajos, consulta la [guía de uso](guia-de-uso.md).

## Inicio y proyectos

Desde **Inicio** puedes crear un proyecto, abrir un `.m2p` o importar SVG, PNG o JPG. El asistente
toma una foto, propone una máscara y deja corregirla antes de abrir el editor. Las pestañas mantienen
los proyectos a mano; **Archivo → Exportar proyecto** guarda una copia `.m2p`.

![Inicio de Taller M2 con accesos a proyectos, división de hoja y máquina](capturas/inicio.png)

## Dividir una hoja en cuatro

1. En el editor, abre **Propiedades → Dividir en piezas**. Elige **La superficie reconocida** si la máscara
   coincide con la hoja. Ajusta los cuatro puntos en la foto si hace falta.
2. Elige **2 columnas × 2 filas**, **Cortes compartidos**, margen **0** y deja **Cortar el contorno** desmarcado.
   Así se generan solo dos líneas interiores que siguen los bordes de la hoja, aunque esté girada.
3. Con **Mostrar vista previa**, comprueba los extremos. **Extender cada extremo (mm)** alarga cada línea en
   ambos lados; en amarillo se indica lo que sobresale. El editor impide añadir trazos que salgan de la mesa.
4. Pulsa **Añadir cortes** y luego **Procesar**. Si ya generaste una división y quieres cambiarla,
   deshaz o elimina las líneas anteriores antes de volver a añadirlas.

![Previsualización de una división 2×2 sobre máscara girada con los extremos resaltados en amarillo](capturas/editor-division.png)

**Resultado real (19 de diciembre de 2026):** el trabajo salió del editor y se ejecutó en la M2. El operador
separó las cuatro piezas con un poco de fuerza en las pequeñas uniones de los bordes. La foto muestra el
recorrido de esa primera prueba, antes de separar la hoja. En la prueba posterior con la extensión activada,
el operador confirmó que las cuatro piezas se separaron sin tirar.

![Foto de la cámara de mesa de la M2 tras el corte: dos trazos cruzados sobre una hoja blanca](capturas/corte-real-2x2.jpg)

## Procesar en la M2

**Procesar** abre la preparación del diseño actual. Si el proyecto tiene varias operaciones, selecciona el
trabajo correspondiente. Con un trabajo en curso, el seguimiento y **Parar** quedan disponibles.

**Tomar foto y calcular trazado → ver en vivo y confirmar que coincide → comprobar con otra foto →
confirmar presencia y medir/preparar → iniciar → comprobar la pieza.** La preparación carga el trabajo con
el láser apagado. El mensaje de fin confirma que la máquina reportó el fin del recorrido. El resultado se
comprueba en la pieza.

![Pantalla Procesar con un trazado de dos líneas en la mesa virtual y los ajustes a la derecha](capturas/procesar.png)

## Imprimir a color

Con el cabezal HANYIN listo y un PNG/JPG seleccionado como **Color**, toma la foto, coloca la imagen y genera
la **Vista previa de color**. Sigue la misma comprobación visual y usa **Medir y preparar la impresión →
Iniciar impresión**. El generador nativo es el predeterminado y ya se probó imprimiendo en la M2.
Para sobreimprimir sin mover el material, consulta
[cómo reutilizar la posición de la última capa](guia-de-uso.md#imprimir-una-segunda-capa-encima-de-otra).

## Notificaciones

Pulsa **Cerrar aviso** cuando aparezca esa opción. Para recuperar el mensaje, abre **Notificaciones**:
la pantalla muestra los últimos 200 avisos del navegador, del más nuevo al más antiguo, con origen,
fecha y hora local. El [registro de trabajos del servidor](desarrollo.md#registro-de-trabajos) se guarda aparte.

![Historial de notificaciones con fecha, hora, origen y mensajes simulados](capturas/notificaciones.png)
