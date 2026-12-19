#ifndef XTOOL_WEB_INK_H
#define XTOOL_WEB_INK_H

#include "web-color.h"

// Los datos de tinta los genera hoy un ayudante externo (oracle/ink_job.py, que usa el generador del
// programa original bajo Wine). No forma parte del producto: si falta, la preparación lo dice y no mide nada.
// Por omisión devuelve el generador nativo ("@native"). Con XTOOL_INK_NATIVE=0 (o un $XTOOL_INK_HELPER válido) busca el
// ayudante con Wine: $XTOOL_INK_HELPER, ../oracle/ink_job.py, oracle/ink_job.py, ../../oracle/ink_job.py.
int web_ink_find_helper(char *out, size_t size);

// Genera gcode.zip para la imagen del plan a la altura z con el desfase del cabezal. `sdk_key` es la clave
// que entrega la M2 en /v1/project/inkjet/params. Ejecuta el ayudante sin shell, con tiempo máximo.
// `tick` (opcional) se llama cada ~100 ms mientras el ayudante trabaja, para mantener viva la conexión con la M2;
// si devuelve distinto de 0 se detiene el ayudante y la generación falla.
int web_ink_generate(const char *helper, const WebColorPlan *plan, double z, double off_x, double off_y,
                     const char *sdk_key, int (*tick)(void *), void *context,
                     uint8_t **zip, size_t *zip_size, char err[XT_ERRLEN]);

#endif
