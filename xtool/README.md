# xtool/ — código del cliente

Servidor local, biblioteca del protocolo, CLI, app SDL3 e interfaz web de la xTool M2 (`JS002`).
La documentación completa está en el [README del repositorio](../README.md) y en [`../docs/`](../docs/):

- [Guía de uso](../docs/guia-de-uso.md) · [Flujos ilustrados](../docs/flujos.md) · [Seguridad](../docs/seguridad.md) · [Arquitectura](../docs/arquitectura.md)
- [API web](../docs/api-web.md) · [Desarrollo](../docs/desarrollo.md) · [Estado](../docs/estado.md)
- [`PROTOCOL.md`](PROTOCOL.md) (protocolo V2), [`commands-js002.txt`](commands-js002.txt) y [`routes.txt`](routes.txt) (rutas de la M2)

## Compilar y probar

```sh
make web && ./build/xtool-web     # http://127.0.0.1:8173/
# En Máquina → "Buscar máquinas" descubre las M2 que ya están en la red local y elige a cuál conectar;
# sin buscar se usa la del USB (172.25.3.1) o la de --connect IP. Solo acepta IPs de red local.
make test test-web                # pruebas sin hardware
make                             # CLI y app SDL3 de referencia
./build/xtool                     # CLI: lista de comandos
```

Con el cable USB la M2 aparece como red RNDIS (`339b:108a`) y responde en `172.25.3.1:28900`.

## Licencias

GPL-3.0-or-later (ver [`../LICENSE`](../LICENSE)). Terceros: Overpass, SIL OFL 1.1 (`assets/fonts/OFL.txt`); Nuklear, stb, nanosvg (`third_party/`).
