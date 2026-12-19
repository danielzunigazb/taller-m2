// Hilo de dispositivo: mantiene la sesión con el M2 y expone estado/imágenes a la UI sin bloquearla.
#ifndef DEVICE_H
#define DEVICE_H

#include <pthread.h>
#include <stdint.h>
#include "../camera.h"

#define DEV_CAMS 3   // 0=far 1=near 2=side (ids de la máquina: far=0 near=1 side=2)

typedef struct {
    uint8_t *rgba;      // propiedad del receptor tras dev_take_image
    int w, h;
    uint32_t seq;
} DevImage;

typedef enum { JS_NONE = 0, JS_PREPARING, JS_READY, JS_RUNNING, JS_DONE, JS_FAILED } JobState;

typedef struct {
    int connected;
    int pairing;         // 1 = esperando que se pulse el botón de la máquina
    char msg[200];       // último mensaje de estado/errores
    char name[64], sn[48], fw[64], code[16];
    char state[32];      // Idle / Processing ...
    double head_temp;    // °C cabezal
    int lid_open;
    int homing, moving;
    int light[4];        // brillo conocido: far, near, left, right (-1 desconocido)
    char laser[48];      // tipo de láser legible (p. ej. "Láser azul 10 W")
    int head_print;      // 1 = el cabezal puesto es el módulo de color (tinta)
    double ink[4];       // tinta restante C, M, Y, K en % (-1 desconocido)
    int cap_off;         // tapa del cartucho de tinta: 1 quitada (lista), 0 puesta, -1 desconocido
    int work_count;      // trabajos realizados
    double laser_hours;  // horas de láser del cabezal
    char wifi_ssid[48], wifi_ip[24];
    int wifi_rssi;       // dBm, 0 si desconocido
    double pos_x, pos_y; // posición del cabezal (mm)
    int beep;            // pitidos activados (-1 desconocido)
    int air_on, smoke_on, headfan_on;   // últimos valores enviados desde la app
    int mat_state;       // 0 sin buscar, 1 buscando, 2 encontrado, 3 no encontrado
    Material mat;        // último material detectado
    char mat_msg[120];
    uint32_t mat_seq;    // cambia con cada detección
    JobState job_state;
    double job_est;      // segundos estimados
    double job_elapsed;  // segundos desde que se inició
    char job_msg[160];   // último mensaje del trabajo (error o información)
    char tool_msg[200];  // resultado de la última herramienta (medición, calibración…)
    int tool_busy;       // 1 mientras una herramienta larga está en curso
    int guide_on;        // luz de guía encendida desde la app
} DevStatus;

typedef struct Dev Dev;

Dev *dev_create(void);
void dev_destroy(Dev *d);
void dev_connect(Dev *d, const char *ip);        // (re)conecta en segundo plano
void dev_disconnect(Dev *d);
void dev_get_status(Dev *d, DevStatus *out);     // copia atómica

// Cámaras: 0=far 1=near 2=side
void dev_request_snap(Dev *d, int cam);
void dev_set_live(Dev *d, int cam, int on);      // bucle continuo de capturas
double dev_video_fps(Dev *d);                    // fps reales de vídeo recibidos (0 si no hay vídeo)
// Devuelve 1 y entrega una imagen nueva si hay una desde la última toma (el llamador libera rgba).
int dev_take_image(Dev *d, int cam, DevImage *out);
void dev_set_light(Dev *d, int which, int brightness);   // which: 0 far 1 near 2 left 3 right

// Trabajos de grabado/corte. Nada se mueve hasta dev_job_start.
void dev_job_prepare(Dev *d, const char *gcode, double est_seconds, double thickness_mm);  // sube el G-code (copia interna)
// Trabajo de color (cabezal de tinta): genera el paquete con el ayudante (necesita el generador del programa original),
// mide la altura sobre la pieza, sube el trabajo y lo deja listo. Después se inicia con dev_job_start como cualquier otro.
void dev_ink_prepare(Dev *d, const char *image, double x_mm, double y_mm, double w_mm, double h_mm);
void dev_job_start(Dev *d);    // solo si hay trabajo listo, la máquina en espera y la tapa cerrada
void dev_job_cancel(Dev *d);   // parada: cancela el trabajo en curso o pendiente
void dev_job_clear(Dev *d);

// Vista cenital rectificada de la mesa (de la última detección). 1 si hay una nueva (liberar rgba).
int dev_take_rect(Dev *d, DevImage *out);

// Control manual (solo con la máquina en reposo y la tapa cerrada; si no, se ignora y se avisa en st.job_msg)
void dev_home(Dev *d);
void dev_goto(Dev *d, double x, double y);
void dev_air(Dev *d, int pct);
void dev_smoke(Dev *d, int pct);
void dev_headfan(Dev *d, int on);
void dev_set_beep(Dev *d, int on);

// Herramientas (la mayoría exige máquina en reposo y tapa cerrada; el resultado va a st.tool_msg)
void dev_pause(Dev *d);
void dev_resume(Dev *d);
void dev_guide(Dev *d, int on);          // luz de guía (emite luz débil)
void dev_measure(Dev *d);                // medir la altura del material (mueve Z, sin láser)
void dev_vibration(Dev *d);              // calibración de vibración
void dev_gyro(Dev *d);                   // calibración del giroscopio
void dev_clean_reset(Dev *d, int touch); // pone a cero el contador de limpieza

// Detecta el material sobre la mesa con la cámara (foto nueva). Resultado en DevStatus.mat. margin = margen del rectángulo limpio (mm)
void dev_detect_material(Dev *d, double margin);

#endif
