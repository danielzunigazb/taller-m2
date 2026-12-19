# Taller M2 · xTool M2 en Linux

[English](README.en.md) · **Español**

Cliente **no oficial e independiente** para la xTool M2 (`JS002`) en Linux: un servidor local en C
que habla el protocolo de la máquina y una interfaz web en español e inglés para diseñar, comprobar con la
cámara, grabar, cortar e imprimir a color. Se abre en tu navegador, sin Electron, Wine ni nube.

> Proyecto sin relación con xTool / Makeblock. El protocolo se obtuvo por ingeniería inversa de xTool
> Studio 1.12.8 y se verificó contra una M2 real. El programa original **no** está en este repositorio.

**Probado en una M2 real:** grabado, división de una hoja en cuatro desde el editor e impresión a color
con el generador nativo. El operador confirmó que, al extender los extremos de los cortes compartidos,
las cuatro piezas se separaron sin tirar de ellas. Ver [estado de validación](docs/estado.md).

[![Editor de Taller M2 con la vista previa de una división 2×2 sobre una hoja girada](docs/capturas/editor-division.png)](docs/flujos.md#dividir-una-hoja-en-cuatro)

*Captura del editor con datos de prueba. Más pantallas y pasos en [Flujos ilustrados](docs/flujos.md).*

## Qué incluye

| Parte | Qué es |
|---|---|
| `xtool-web` | Servidor local con editor, asistente de cámara, preparación de trabajos, máquina, control, mantenimiento e historial de notificaciones |
| `xtool` | CLI del protocolo: estado, cámaras, movimiento, subida y control de trabajos, calibraciones |
| `xtool-studio` | App de escritorio SDL3 + Nuklear (referencia y respaldo; la web es la interfaz principal) |
| `libxtool` | Sesión TLS + WebSocket V2, tramas, emparejamiento, eventos |
| `oracle/` | Scripts de **desarrollo** que usan el programa original bajo Wine como referencia (solo para tinta; no forman parte del producto) |

## Inicio rápido

En **Arch Linux x86_64**, descarga `taller-m2-…-x86_64.pkg.tar.zst` de [Releases](https://github.com/danielzunigazb/xtool-m2-linux/releases)
si está disponible para la versión que buscas. Instálalo con `sudo pacman -U ./taller-m2-*-x86_64.pkg.tar.zst` y ejecuta `xtool-web`.
Para Fedora u otras distribuciones, consulta [Instalación](docs/instalacion.md).

### Compilar y ejecutar desde el repositorio

Requisitos (Arch): `base-devel openssl cjson libevent libpng libjpeg-turbo ffmpeg zlib`.
SDL3 solo se necesita para compilar la app de referencia.

```sh
git clone https://github.com/danielzunigazb/xtool-m2-linux.git
cd xtool-m2-linux/xtool
make web
./build/xtool-web          # abre http://127.0.0.1:8173/
```

El selector **Español / English** está en la cabecera y recuerda el idioma en este navegador.

Conecta la M2 por USB: aparece como red RNDIS y responde en `172.25.3.1:28900`
(`--connect IP` elige otra dirección). Para una M2 que ya esté en la misma WiFi, usa **Máquina → Buscar máquinas**.

Para probar **sin máquina**, desde `xtool/`:

```sh
make build/xtool-web-sim
./build/xtool-web-sim --connect simulated
```

Ambos servidores usan `127.0.0.1:8173`. Si el servidor real está en uso, consulta las
[opciones de desarrollo](docs/desarrollo.md#ejecutar) antes de cambiar al simulador.

## Cómo se trabaja

1. **Inicio** → *Nuevo proyecto* (o el **+** de las pestañas).
2. El asistente toma una **foto de la mesa**, propone la **máscara** de la superficie y tú la corriges.
3. Eliges **qué hacer** (grabar, cortar, grabar y cortar, imprimir a color) y un **material** de referencia.
4. El **editor** (432 × 339 mm) abre con tu foto de fondo; dibujas o importas SVG, PNG o JPG.
5. **Procesar** calcula el trazado, lo muestra sobre el **vídeo en vivo** y exige que **tú** confirmes que coincide con la pieza.
6. Comprueba la posición con otra foto y confirma tu presencia → *Medir y preparar* (enfoque y carga) → *Iniciar láser* o *Iniciar impresión*. **Parar** queda a mano durante el trabajo.
7. Comprueba la pieza al terminar. La barra muestra el seguimiento del trabajo; **Notificaciones** conserva los avisos con hora local.

Guía completa: [`docs/guia-de-uso.md`](docs/guia-de-uso.md).

## Seguridad en una frase

Nada emite láser ni mueve la máquina sin una acción explícita tuya, con la tapa cerrada, la M2 en reposo y
una comprobación visual hecha por ti; el detector de cambios de escena es solo una protección adicional.
Detalle en [`docs/seguridad.md`](docs/seguridad.md).

## Documentación

| Documento | Contenido |
|---|---|
| [Flujos ilustrados](docs/flujos.md) | Inicio, división de hoja, Procesar, color y notificaciones; capturas y resultado físico |
| [`docs/guia-de-uso.md`](docs/guia-de-uso.md) | Flujo completo, editor, atajos, materiales, color, solución de problemas |
| [`docs/seguridad.md`](docs/seguridad.md) | Reglas, bloqueos, límites y qué no garantiza el software |
| [`docs/arquitectura.md`](docs/arquitectura.md) | Módulos, hilos, ciclo de vida de un trabajo, datos en el navegador |
| [`docs/api-web.md`](docs/api-web.md) | Rutas HTTP y cabeceras del servidor local |
| [`docs/desarrollo.md`](docs/desarrollo.md) | Compilar, pruebas, simulador, convenciones, registro de trabajos |
| [`docs/estado.md`](docs/estado.md) | Qué está verificado, qué no, y qué falta respecto a xTool Studio |
| [`xtool/PROTOCOL.md`](xtool/PROTOCOL.md) · [`ESTUDIO-M2.md`](ESTUDIO-M2.md) | Protocolo y capacidades del `JS002` |
| [`estudio/tinta/PROCEDIMIENTO.md`](estudio/tinta/PROCEDIMIENTO.md) | Impresión a color: ajustes y calibración medidos |
| [`PRODUCT.md`](PRODUCT.md) · [`DESIGN.md`](DESIGN.md) | Propósito, usuarios y dirección visual |

## Licencias

Copyright (C) 2026 Daniel Zuñiga. Este programa es software libre: puedes redistribuirlo y modificarlo bajo los términos de
la **GNU General Public License v3.0 o posterior** (`GPL-3.0-or-later`); consulta [`LICENSE`](LICENSE). Se distribuye
**sin ninguna garantía**, ni siquiera de comerciabilidad o idoneidad para un fin concreto. El uso de un láser es bajo tu
responsabilidad (ver [`docs/seguridad.md`](docs/seguridad.md)).

Componentes de terceros (compatibles con la GPL, conservan su licencia):
Overpass, SIL OFL 1.1 (`xtool/assets/fonts/OFL.txt`); Nuklear, stb y nanosvg, dominio público / MIT / zlib
(`xtool/third_party/`).
