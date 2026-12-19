# Instalación en Linux

## Arch Linux x86_64

Descarga `taller-m2-…-x86_64.pkg.tar.zst` desde [Releases](https://github.com/danielzunigazb/xtool-m2-linux/releases).
Si la versión que buscas no incluye el paquete, usa la instalación desde código fuente.
Con un solo paquete de Taller M2 en el directorio actual:

```sh
sudo pacman -U ./taller-m2-*-x86_64.pkg.tar.zst
xtool-web
```

## Fedora y otras distribuciones

Instala un compilador C, Make, pkg-config y los paquetes de desarrollo de OpenSSL, cJSON, libevent,
libpng, **TurboJPEG 3 o posterior**, FFmpeg (`libavcodec`, `libswscale`, `libavutil`) y zlib.
Por ejemplo, en Fedora con TurboJPEG 3:

```sh
sudo dnf install gcc make git pkgconf-pkg-config openssl-devel cjson-devel \
  libevent-devel libpng-devel turbojpeg-devel ffmpeg-free-devel zlib-devel
```

Si tu distribución solo ofrece TurboJPEG 2.x, esos encabezados no bastan para compilar esta versión de Taller M2.

```sh
git clone https://github.com/danielzunigazb/xtool-m2-linux.git
cd xtool-m2-linux/xtool
make web build/xtool
sudo make install-web
xtool-web
```

`install-web` instala el servidor, la interfaz y el CLI. Usa `/usr/local` por omisión; puedes cambiarlo con
`PREFIX`. La app de referencia SDL3 se instala aparte con `make install`.

## Abrir la interfaz

Con `xtool-web` en marcha, abre <http://127.0.0.1:8173/>. Puedes pasar `--connect IP` para elegir la dirección
de la M2. Para arrancarlo al iniciar sesión en una distribución con systemd:

```sh
systemctl --user daemon-reload
systemctl --user enable --now xtool-web.service
```

El servicio es opcional. Para usarlo, cierra antes cualquier instancia del servidor iniciada desde la terminal.
