# Taller M2 · xTool M2 on Linux

**English** · [Español](README.md)

Taller M2 is an **unofficial, independent** Linux application for the xTool M2 (`JS002`). A local C server talks to
the machine, and a browser interface in English and Spanish lets you design, check placement with the camera,
engrave, cut, and print in color. No Electron, Wine, account, or cloud service is required for everyday use.

**Verified on a real M2:** engraving, cutting a sheet into four pieces from the editor, and color printing with the
native generator. The operator confirmed that extending the shared cut ends let all four paper pieces separate
cleanly without pulling.

[![Taller M2 editor previewing a 2 by 2 cut on a rotated sheet](docs/capturas/editor-division.png)](docs/flujos.md#dividir-una-hoja-en-cuatro)

*Editor with sample data. The [illustrated workflows](docs/flujos.md) also show the result on a real sheet.*

## Quick start

On **Arch Linux x86_64**, install the `.pkg.tar.zst` from [Releases](https://github.com/danielzunigazb/xtool-m2-linux/releases)
when available: `sudo pacman -U ./taller-m2-*-x86_64.pkg.tar.zst`, then run `xtool-web`. See the
[installation guide](docs/instalacion.md) for Fedora and other distributions.

### Build and run from the repository

On Arch Linux, install `base-devel openssl cjson libevent libpng libjpeg-turbo ffmpeg zlib`.
SDL3 is only needed for the reference desktop app.

```sh
git clone https://github.com/danielzunigazb/xtool-m2-linux.git
cd xtool-m2-linux/xtool
make web
./build/xtool-web
```

Open [http://127.0.0.1:8173/](http://127.0.0.1:8173/) and choose **English** in the header. Your browser remembers
the selection. The M2 appears as a USB network device at `172.25.3.1:28900`; use `--connect IP` to specify another
address or **Machine → Find machines** for an M2 already on your local Wi-Fi network.

To try the application without a machine, run the simulator from `xtool/`. It uses the same port as the real server.
Do not stop the real server while a job is active.

```sh
make build/xtool-web-sim
./build/xtool-web-sim --connect simulated
```

## Workflow

1. Create a project or open an SVG, PNG, JPG, or `.m2p`. The setup wizard takes a photo and lets you adjust the
   proposed outline of the material.
2. Draw or import graphics in the 432 × 339 mm editor. For a 2 × 2 sheet split, use two rows and two columns
   with shared cuts, zero margin, and no outer cut.
3. Open **Process**, calculate the toolpath, check it against the live view, and verify the placement with
   another photo.
4. Confirm that you are at the machine, then measure and prepare. Preparation loads the job without firing the
   laser or printing. Start the job explicitly. **Stop** stays available while the job is active.
5. Inspect the finished piece. **Notifications** keeps recent messages with local timestamps, including those
   you dismiss. The server also keeps a separate job log.

For color, use a PNG or JPG and an installed, calibrated HANYIN module. The native C generator is the default.
See the [color workflow](docs/guia-de-uso.md#5-imprimir-a-color) for cartridge checks and overlaying a second layer.

## Repository

| Path | Contents |
|---|---|
| [`xtool/web/`](xtool/web/) | Browser interface, editor, camera, job controls, maintenance, and language catalog |
| [`xtool/src/`](xtool/src/) | Native server, protocol library, CLI, and SDL3 reference application |
| [`xtool/tests/`](xtool/tests/) | Offline tests; from `xtool/`, run `make test test-web` |
| [`docs/`](docs/) | User guide, screenshots, validation status, architecture, and internal HTTP API |

Detailed documents are currently in Spanish: [User guide](docs/guia-de-uso.md) · [Illustrated workflows](docs/flujos.md) ·
[Safety](docs/seguridad.md) · [Validation status](docs/estado.md) · [Development](docs/desarrollo.md) ·
[Architecture](docs/arquitectura.md) · [Web API](docs/api-web.md).

Taller M2 is not affiliated with xTool or Makeblock. The application supports the M2 (`JS002`) only.
See [validation status](docs/estado.md) for machine features still pending.

## License

Copyright © 2026 Daniel Zuñiga. Distributed under the [GNU General Public License v3.0 or later](LICENSE).
Bundled third-party components retain their respective licenses.
