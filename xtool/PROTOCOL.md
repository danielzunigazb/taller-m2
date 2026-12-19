# Protocolo xTool (sacado de xTool Studio 1.12.8, extensión JS002 = M2)

Fuente: `asar/.vite/build/discover-worker.*.cjs` y `renderer/editor/static/js/src.*.js`.
Todo lo marcado como (?) es hipótesis pendiente de verificar contra el M2 real.

## M2 = JS002
- protocolVersion `V2`, canales `USB` y `WIFI`, ambos `channelType: socket`.

## Descubrimiento WiFi (UDP multicast)
- Grupo `224.0.1.77`, puerto UDP `20000`.
- La app envía JSON: `{"ip":"<ip local>","port":<puerto udp local>,"requestId":<ms epoch>}`.
- Repite 3 veces con 3 s de pausa (UDP_COUNT=3, UDP_DELAY=3000).
- Las máquinas responden por unicast al `ip:port` indicado con JSON. Campos V2 vistos:
  `deviceCode, deviceId, deviceName, deviceSn (o deviceSN), netType, firmwareVersion,
  platformVersion, wifiSignal, version, requestId`.
- Hay también un barrido TCP al puerto 8080 de la subred (LAN scan) como respaldo.

## Puertos (V1/V2)
- HTTP: `8080` (V1: `GET /system?action=version`).
- WebSocket `ws://` : `8081`; `wss://`: `28900`.
- Heartbeat JSON: `{"type":"request","method":"GET","url":"/v1/user/ping","transactionId":65500,"data":{},"params":{}}`
  (la respuesta "pong" se reconoce por `transactionId == 65510`).
- Tipos de trama en el WS (campo protocolType): 1=F0F7, 2=F3F4, 3=F8F9, 4=JSON, 5=BUFFER,
  32=NETWORK_CONFIG, 33=FILE_TRANSFER, 34=MEDIA_STREAM. Ping de media = byte 0x02 + CRC16.

## V2 por USB (VERIFICADO con el M2 real)
- El M2 enumera como `339b:108a "makeblock-cm"`, red USB **RNDIS** (`rndis_host`). Linux crea
  `enp0s20f0u1`, el M2 da DHCP: host `172.25.3.2/24`, máquina `172.25.3.1`.
- Puertos abiertos en la máquina: `28900` (wss) y `22` (ssh, sin usar). `8080`/`8081`/`23333` cerrados.
- `28900` = TLS 1.2 (ECDHE-ECDSA-CHACHA20), cert `CN=xtooldevice.com`, CA privada
  "xTool Trust Root" (O=Makeblock Europe B.V.). No pide cert de cliente. HTTP plano no responde.
- Upgrade: `GET /websocket?id=<uuid4>&function=instruction` (también `file_stream`, `media_stream`).
  Responde `101`. Máscara de cliente obligatoria (RFC 6455).
- Trama sobre WS (binaria, big-endian), 10 bytes de cabecera + payload:
  `BA BE | len(3) | type | crc16(payload)(2) | crc16(cab[0..7])(2) | payload`
  - bit 7 del byte `type` = 1 si NO hay crc de payload. type JSON = 4.
  - CRC-16/ARC (poly 0xA001 reflejado, init 0).
- Mensaje JSON: `{"type":"request","method":"GET","url":"/v1/user/ping","transactionId":65500,"data":{},"params":{}}`
  -> `{"code":0,"data":{},"message":"pong","transactionId":65500,"type":"response"}`
- Emparejamiento: tras abrir, la app manda `GET /v1/user/parity` con
  `data:{userID:"mk-guest", userKey:"bWFrZWJsb2NrLXh0b29s", timezone, token, manualConnect}`.
  Estados: success / need_button_press / flow_blocked / button_timeout.
  VERIFICADO por USB: respondió sin pedir botón -> `{"code":0,"data":{"authState":"TOKEN_AUTHORIZED","token":"<32 hex>"},"message":"user auth success"}`.
  El `token` se puede reenviar en `data.token` en conexiones futuras (no lo guardamos aún).
  VERIFICADO por WiFi (192.168.1.x): la primera vez pide botón físico (406 `need button confirm`); el parity
  devuelve además `data.sessionToken` y **cada petición posterior debe llevar `"sessionToken":"…"` como campo
  de primer nivel**; sin él, 403 `session token invalid or expired`. Por USB llega vacío y no se exige.
  La M2 por WiFi NO responde al multicast de descubrimiento: se encuentra probando TCP 28900 en la subred.
- Tras autenticar, la máquina empuja eventos: `{"method":"REPORT","type":"request","data":{"/v1/platform/device/state":{"mode":"Idle"}}}`.
  Las rutas de estado son tipo `/v1/platform/...`.
- La máquina cerró el WS tras ~1 s: falta mantener el heartbeat (ping cada 3 s, config `heartbeatInterval:3000`)
  y/o responder los REPORT (`type:"request"` con `transactionId`). Pendiente.

## USB V1 (otras máquinas, no el M2)
- V1 (serie): CH340 `1a86:7523` (también `28e9:018a`), 230400 baudios, comandos de texto
  `M99` (versión), `M100` (nombre), `M304` (SN). Trama binaria F0F7: 0xF0 ... 0xF7, checksum = suma & 0x7F.
- V2 por USB con "socket": (?) probablemente red USB (RNDIS/CDC-ECM) y mismo WS/HTTP. Pendiente de ver con el M2.

## UCP (otro protocolo, puerto por defecto 23333, `/healthz`, `/ucp.v1.<Service>/<Method>`)
- Presente en máquinas nuevas. (?) Probablemente no aplica al M2.
