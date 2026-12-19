# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

Aplicación web local para el escritorio Linux.

## Stack

Servidor nativo C17/gnu17 y navegador con HTML, CSS y JavaScript sin empaquetador.
La app SDL3/Nuklear queda como referencia. El flujo habitual no requiere Electron ni Wine.

## Users

Dos personas, en un taller doméstico: el usuario (desarrollador, dueño de la máquina) y su padre.
El padre no es técnico. La app debe poder usarse sin conocimientos de láser ni de CAM:
intuitiva, bonita, entendible y fácil, sin complicaciones. Sesiones con la máquina físicamente delante.

## Product Purpose

Reemplazar xTool Studio (solo Windows/Electron) en Linux para la xTool M2: diseñar, previsualizar,
enviar trabajos y operar la máquina (cámaras, luces, accesorios, estado, calibraciones)
desde una aplicación local. La cobertura y las funciones pendientes se detallan en [Estado](docs/estado.md).

## Positioning

Herramienta local de taller en español e inglés, con cámara y colocación del diseño en la misma pantalla.
Se abre en el navegador habitual y funciona sin cuenta ni internet.

## Operating Context

- Máquina: xTool M2 (deviceCode JS002), cabezal láser azul 10 W, 3 cámaras (far, near, side), luces de relleno.
- Conexión: USB (red RNDIS, 172.25.3.1) y WiFi, protocolo V2 sobre WebSocket+TLS (puerto 28900).
- Entorno: Arch Linux, escritorio X11/Wayland.
- La máquina emite luz láser: la seguridad (tapa abierta, estado, confirmaciones) es parte del uso real.

## Capabilities and Constraints

- Solo M2; interfaz en español e inglés. No abstraer para otros modelos.
- Objetivo: todas las capacidades del M2 accesibles desde la app (no CLI como interfaz principal).
- Grabado, división de hoja e impresión a color con generador nativo probados desde la web en la M2 real.
- Rotatorio, control del elevador, alta WiFi y actualizaciones de firmware siguen pendientes.
- Terminología del dominio: "cabezal", "tapa", "luz de relleno", "cámara lejana/cabezal/lateral".

## Brand Commitments

**Taller M2**. Proyecto independiente de xTool y Makeblock.

## Evidence on Hand

- [Capturas de la interfaz y foto del corte de prueba en una M2](docs/flujos.md).
- Protocolo documentado en `xtool/PROTOCOL.md`; rutas en `xtool/routes.txt`.

## Product Principles

1. Un usuario no técnico debe poder completar una tarea sin ayuda: la pantalla dice qué hacer y qué pasó.
2. Lo peligroso (láser, movimiento) nunca ocurre por accidente: requiere intención explícita y muestra el estado real de la máquina.
3. La UI nunca se bloquea esperando a la máquina; el estado mostrado es siempre el real.
4. Todo es local: sin cuenta, sin nube, sin telemetría.
5. Rápida de verdad: arranque inmediato y respuesta fluida son una característica del producto.

## Accessibility & Inclusion

El padre del usuario es un usuario no técnico y posiblemente de más edad: texto legible a tamaño
generoso, contraste alto, objetivos de clic grandes y etiquetas en lenguaje llano.
