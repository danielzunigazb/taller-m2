// libxtool: cliente del protocolo V2 de xTool (M2 / JS002) por USB (RNDIS) o WiFi.
#ifndef XTOOL_H
#define XTOOL_H

#include <stddef.h>
#include <stdint.h>
#include <cjson/cJSON.h>

#define XT_DEFAULT_PORT 28900
#define XT_ERRLEN 256

typedef struct xt xt;

// Tipos de trama xTool (campo type de la cabecera)
enum {
    XT_T_F0F7 = 1, XT_T_F3F4 = 2, XT_T_F8F9 = 3, XT_T_JSON = 4, XT_T_BUFFER = 5,
    XT_T_NETCFG = 32, XT_T_FILE = 33, XT_T_MEDIA = 34
};

// Callback de eventos REPORT empujados por la máquina. `msg` es válido solo durante la llamada.
typedef void (*xt_event_cb)(const cJSON *msg, void *user);

// ---- bajo nivel (probado con tests, sin red) ----
uint16_t xt_crc16(const uint8_t *p, size_t n);
size_t   xt_frame_encode(uint8_t *out, const uint8_t *payload, size_t len, int type, int with_crc);
// Devuelve 0 ok, <0 error (-1 magic, -2 crc cabecera, -3 crc payload, -4 incompleta). Rellena type/len/payload_off.
int      xt_frame_decode(const uint8_t *in, size_t n, int *type, size_t *len, size_t *payload_off);

// ---- sesión ----
// Abre TLS+WebSocket. function = "instruction" | "file_stream" | "media_stream". NULL si falla (err relleno).
xt *xt_open(const char *ip, int port, const char *function, char *err);
void xt_close(xt *x);
void xt_set_event_cb(xt *x, xt_event_cb cb, void *user);

// Empareja con la máquina (GET /v1/user/parity). token puede ser NULL (sesión nueva).
// Devuelve 0 si autorizado. authState y token se leen con xt_auth_state/xt_token.
// Si la máquina pide confirmación física (código 406, típico por WiFi) y button_timeout_ms > 0,
// llama a cb(XT_LOGIN_NEED_BUTTON) y consulta /v1/user/auth-status cada segundo hasta que la
// persona pulse el botón de la máquina o venza el plazo. Con button_timeout_ms == 0 falla en seguida.
enum { XT_LOGIN_NEED_BUTTON = 1 };
typedef void (*xt_login_cb)(int event, void *user);
int xt_login_ex(xt *x, const char *token, int timeout_ms, int button_timeout_ms,
                xt_login_cb cb, void *user, char *err);
int xt_login(xt *x, const char *token, int timeout_ms, char *err);
// Tokens de sesión por IP (fichero 0600 en ~/.config/xtool-studio/tokens). load: 1 si existe.
int xt_token_load(const char *ip, char *out, size_t n);
int xt_token_save(const char *ip, const char *token);
// Devuelve 1 si el último intento de login terminó pidiendo pulsar el botón (y no se pulsó a tiempo).
int xt_login_needed_button(const xt *x);
const char *xt_auth_state(const xt *x);
const char *xt_token(const xt *x);

// Petición con correlación. params/data pueden ser NULL (se envía {}). El heartbeat se mantiene solo.
// Devuelve 0 si code==0; el objeto de respuesta completo queda en *resp (liberar con cJSON_Delete).
// <0: error de transporte/timeout; >0: código de error de la máquina.
int xt_request(xt *x, const char *method, const char *url, const cJSON *params, const cJSON *data,
               int timeout_ms, cJSON **resp, char *err);

// Procesa mensajes entrantes (eventos + heartbeat) durante ms. Útil para `watch`. 0 ok, <0 conexión caída.
int xt_pump(xt *x, int ms);

// Envío de bytes crudos por el canal (para transferencia de ficheros). 0 ok.
int xt_send_frame(xt *x, int type, const uint8_t *payload, size_t len, int with_crc);
// Lee un mensaje (xframe ya validado). 1 mensaje, 0 timeout, <0 error. *payload malloc'd (liberar con free).
int xt_recv_frame(xt *x, int timeout_ms, int *type, uint8_t **payload, size_t *len);


// ---- transferencia de ficheros (canal file_stream, mismo id de conexión) ----
typedef void (*xt_progress_cb)(size_t done, size_t total, void *user);
// Descarga un fichero de la máquina (p. ej. filetype=5 para fotos de cámara). Verifica MD5.
// 0 ok (*out malloc'd, liberar con free); <0 error con `err`.
int xt_download(xt *x, int filetype, const char *filename, uint8_t **out, size_t *outlen,
                xt_progress_cb prog, void *user, char *err);

// Sube un fichero (p. ej. filetype=1 para G-code). 0 ok; <0 error con `err`.
int xt_upload(xt *x, int filetype, const char *filename, const uint8_t *data, size_t len,
              xt_progress_cb prog, void *user, char *err);

// ---- movimiento y periféricos (la máquina debe estar en reposo y con la tapa cerrada: lo comprueba quien llama) ----
// Ir a una coordenada de la mesa (mm) con el láser apagado; espera al fin del movimiento si wait_ms > 0.
int xt_goto(xt *x, double px, double py, double speed_mm_min, int wait_ms, char *err);
int xt_home(xt *x, const char *axis /* "ALL" | "Z" */, int wait_ms, char *err);
int xt_position(xt *x, double *px, double *py, double *pz, char *err);
int xt_air_pump(xt *x, int speed_pct, char *err);
int xt_smoke_fan(xt *x, int speed_pct, char *err);
int xt_head_fan(xt *x, int on, char *err);
int xt_set_config(xt *x, const char *key, const cJSON *val, char *err);

// ---- funciones de hardware adicionales (todas devuelven 0 = ok, >0 = la máquina la rechazó, <0 = error de conexión) ----
int xt_job_pause(xt *x, char *err);
int xt_job_resume(xt *x, char *err);
int xt_job_cancel(xt *x, char *err);
int xt_weak_laser(xt *x, int on, char *err);                       // luz de guía; emite luz débil
int xt_calibration_mode(xt *x, int on, char *err);
int xt_measure_height(xt *x, int wait_ms, char *json, size_t jn, char *err);   // mueve Z hasta tocar la pieza
int xt_vibration_calibration(xt *x, int start, int wait_ms, char *json, size_t jn, char *err);
// 1: detenida antes de iniciar o parada aceptada; 0: evento de resultado.
int xt_vibration_interruptible(xt *x, int wait_ms, int (*cancel)(void *), void *user,
                               char *json, size_t jn, char *err);
int xt_gyro_calibration(xt *x, char *err);
int xt_reset_clean_time(xt *x, int touch, char *err);              // pone a cero el contador de limpieza (del cabezal o del toque)
int xt_set_name(xt *x, const char *name, char *err);
int xt_state_sync(xt *x, char *err);

int xt_head_type(xt *x, char *type, size_t n, char *err);   // tipo de cabezal instalado ("LASER_BLUE_10W", "PRINT"...)

int xt_measure_at_mode(xt *x, int calib_mode, double px, double py, double ret_speed, double *dist, int *code, char *err);
int xt_measure_at(xt *x, double px, double py, double ret_speed, double *dist, int *code, char *err);   // va al punto y mide la distancia en Z (sin láser)

// ---- fichero de calibración del cabezal (<SN>/calib.json) ----
int xt_calib_read(xt *x, const char *sn, cJSON **out, char *err);
int xt_calib_write(xt *x, const char *sn, const cJSON *calib, char *err);   // escribe también calib_md5.json
void xt_calib_md5_of(const cJSON *calib, char out[33]);

int xt_goto3(xt *x, double px, double py, double pz, double speed_mm_min, int wait_ms, char *err);   // como xt_goto pero con z (mm de bajada)

// ---- vídeo en vivo (canal media_stream) ----
xt *xt_media_channel(xt *x, char *err);
int xt_media_recv(xt *x, int timeout_ms, uint8_t **payload, size_t *len, int *type);   // 1 trama, 0 sin datos, <0 error
int xt_camera_live(xt *x, const char *name, int start, char *err);

#endif
