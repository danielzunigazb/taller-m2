# Desarrollo

## Requisitos

Arch Linux (o similar), compilador C con soporte C17/gnu17 y estas bibliotecas (con `pkg-config`):

`openssl`, `cjson`, `libevent`, `libpng`, `libjpeg-turbo` 3 o posterior (`turbojpeg`), `ffmpeg` (`libavcodec`, `libswscale`, `libavutil`),
`zlib` y `sdl3` solo para la app de referencia. Las pruebas de interfaz se hicieron en Chromium, que no es dependencia
del proyecto.

## Compilar

Desde `xtool/`:

```sh
make web                 # xtool-web (servidor + interfaz web)
make                     # xtool, xtool-studio, xtool-discover, xtool-ws
make build/xtool-web-sim # servidor simulado (sin conexión a la M2)
sudo make install-web    # servidor, CLI, recursos y servicio de usuario en /usr/local
sudo make install PREFIX=/usr/local   # binarios, fuentes y lanzador de escritorio de la app SDL3
make clean
```

`install-web` admite `PREFIX` y `DESTDIR`. El lanzador instalado funciona desde cualquier directorio.
Para activar el servicio de usuario, sigue la [guía de instalación](instalacion.md#abrir-la-interfaz).

El servidor está escrito en C y la interfaz usa HTML, CSS y JavaScript. No requiere Electron ni Wine; Wine se usa
en `oracle/` como referencia de desarrollo y como alternativa opcional al generador nativo de tinta.

## Ejecutar

```sh
./build/xtool-web [--connect IP] [--stop-live]    # http://127.0.0.1:8173/
./build/xtool-web-sim --connect simulated          # todo simulado; foto de prueba
XTOOL_SIM_COLOR=ready   ./build/xtool-web-sim --connect simulated   # cartucho HANYIN apto
XTOOL_SIM_COLOR=covered ./build/xtool-web-sim --connect simulated   # tapa del cartucho puesta
./build/xtool status                               # CLI; `xtool` sin argumentos lista los comandos
```

`--stop-live` pide a la M2 cerrar un vídeo en vivo abierto por otra aplicación antes de usarla.

**No reinicies `xtool-web` con un trabajo activo**: al cerrarse cancela el trabajo en la M2. Los cambios de `xtool/web/`
se sirven desde disco sin reiniciar; los de C solo se activan al reiniciar.
El simulador y el servidor real se enlazan al mismo puerto, `8173`. Para revisar solo la interfaz mientras la M2
está ocupada, sirve los recursos estáticos en otro origen y sustituye `/api/…` con respuestas de prueba; no reenvíes
esas peticiones al servidor real.

## Pruebas

| Comando | Qué cubre |
|---|---|
| `make test` | Tramas, generación y verificación de G-code, cámara, alineación y detección de cuatro bordes con fotos guardadas |
| `make test-web` | Diseño SVG/PNG/JPG, ciclo de trabajo con transporte simulado, mantenimiento, color y generador de tinta nativo |
| `node --test tests/*.cjs` | Autoguardado, conflictos entre pestañas, cambio de fase, reinicio del servidor y geometría del editor |
| `unshare -Urn sh -c 'ip link set lo up && python3 tests/test_web_instance.py'` | HTTP real contra `build/xtool-web-sim`: rechaza una instancia anterior tras reiniciar, aunque se reutilice el número de plan. No usa el puerto del servidor real |

Las pruebas **no usan hardware**. El simulador imita el formato real de los eventos de la M2; un fallo real (buscar el
aviso de fin en el campo equivocado) pasó desapercibido cuando el simulador usaba el mismo formato erróneo, así que ante
un cambio de protocolo comprueba el formato contra la máquina.

GitHub Actions compila y ejecuta estas pruebas en cada pull request, push a `main` y etiqueta `v*`. También genera
e instala un paquete Arch x86_64 y comprueba que el servidor instalado entregue la interfaz y las fuentes desde fuera
del repositorio. En una etiqueta estable como `v1.1.0`, adjunta el `.pkg.tar.zst` a la release tras pasar las pruebas.

Para reproducir el paquete en Arch, ejecuta como usuario normal desde la raíz del repositorio:

```sh
PKGDEST="$PWD/dist" bash xtool/packaging/arch/build.sh
```

El empaquetado usa `HEAD` por omisión; puedes pasar una etiqueta o un commit. Incluye los archivos de ese commit,
no los cambios sin commit.

Pruebas de interfaz: recorre [los flujos](flujos.md) en el simulador o con respuestas HTTP de prueba. Para revisar la división,
usa una máscara girada y comprueba que los extremos de la vista previa coincidan con los objetos añadidos y no salgan
de la mesa. Simula dos trabajos seguidos: **Procesar** debe abrir el diseño actual, **Parar** debe permanecer visible cuando
el trabajo está activo y el historial debe conservar los avisos después de cerrar uno y recargar.

## Tinta: ayudante y pruebas

Por omisión la web usa el generador nativo en C (`src/ink-native.c`, sin Wine ni ImageMagick); las pruebas son `make build/test_ink_native` (y `XTOOL_TEST_SDK=<archivo con la clave del cabezal en base64>` para la comprobación completa del paquete). Con `XTOOL_INK_NATIVE=0` genera los datos llamando a `oracle/ink_job.py` (Wine + ImageMagick). Variables: `XTOOL_INK_NATIVE` (`1` fuerza el nativo, `0` lo desactiva), `XTOOL_INK_HELPER` (ruta del
ayudante) y, para el ayudante, `INK_SDK_FILE` (clave ya leída; la pasa el servidor). Para pruebas existe
`tests/fake_ink_helper.py`, que escribe un zip mínimo sin Wine: `test_web_laser` lo usa para comprobar bloqueos, altura en el
centro, paquete, inicio, ausencia de pausa, parada y fin. Con el simulador:
`XTOOL_SIM_COLOR=ready XTOOL_INK_HELPER=tests/fake_ink_helper.py ./build/xtool-web-sim --connect simulated`.

Variables extra de la parte de color: `XTOOL_INK_FREE_MB` fija a mano la memoria disponible que ve la comprobación previa del
ayudante (pruebas), `XTOOL_LAST_COLOR` es la ruta del archivo con la última capa impresa (por omisión
`~/.local/state/xtool/last-color.json`; `off` lo desactiva; el simulador no lo escribe). Medidas: el ayudante con Wine usa ~960 MB
y el nativo 233 MB para una capa de 190 × 95 mm.

El servidor simulado acepta `--connect simulated`; el servidor real solo acepta una IPv4 de red local (10/8, 172.16/12,
192.168/16, 169.254/16).

## Registro de trabajos

`web-laser.c` añade una línea JSON a `~/.local/state/xtool/jobs.jsonl` en cada cambio de fase (o a `$XTOOL_JOB_LOG`;
`XTOOL_JOB_LOG=off` lo desactiva). Campos: `hora`, `plan`, `fase`, `modo`, `potencia_pct`, `rapidez_mm_s`, `pasadas`,
`grosor_mm`, `duracion_estimada_s`, `centro_x_mm`, `centro_y_mm`, `distancia_medida_mm`, `mensaje`. El simulador y los tests
no escriben en el registro real.
Para los avisos mostrados al operador, consulta **Notificaciones** en el navegador; es un historial distinto.

## Convenciones

- C17 (`gnu17` en cámara/escena/trabajos), `-Wall -Wextra -Wpedantic`. Español en mensajes y comentarios.
- Las comprobaciones de seguridad viven **en C**; la interfaz solo las refleja. No muevas un bloqueo al JavaScript.
- Cada `POST` nuevo lleva `Origin`, `X-Mesa` con su intención y, si puede actuar sobre la M2, comprobaciones de reposo y tapa.
- JavaScript sin dependencias: `'use strict'`, un bloque `{ … }` por archivo y nada en el ámbito global salvo la API explícita
  (`window.editor`, `window.laserController`, `window.createLive`…). CSP sin estilos en línea: usa clases o `element.style`.
- Para texto de interfaz dinámico usa `uiText('Texto fuente')` o `` uiText`Texto ${value}` `` y añade la traducción
  a `xtool/web/i18n-en.js`. En HTML se traducen los textos y atributos accesibles existentes al cargar la página.
  Conserva las claves de la API, los ajustes, nombres de usuario y valores de formulario independientes del idioma.
- Los textos de interfaz explican qué hacer y qué pasó, en lenguaje llano (ver [`PRODUCT.md`](../PRODUCT.md)).

## Qué no se versiona

El `.gitignore` excluye el programa original de xTool y sus extractos (`app/`, `asar/`, `extracted/`, `ext-js002/`,
`ext-runtime/`, el instalador `.exe`), `xtool/build/` y los datos generados de `oracle/` (`work/`, `jobs/`).
El protocolo se documenta con notas propias en `xtool/PROTOCOL.md` y `ESTUDIO-M2.md`.

## Estructura del repositorio

```
README.md  docs/         documentación
docs/capturas/           imágenes de los flujos ilustrados
xtool/src  xtool/web     servidor, protocolo, interfaz
xtool/tests              pruebas
xtool/packaging/         lanzadores y ejemplo de servicio de usuario
xtool/third_party        Nuklear, stb, nanosvg
estudio/tinta            medidas y procedimiento de impresión a color
oracle/                  scripts de desarrollo con el original bajo Wine (no es producto)
```
