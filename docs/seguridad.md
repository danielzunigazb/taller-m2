# Seguridad

La M2 emite luz láser y mueve piezas: la seguridad forma parte del uso real. Este documento describe lo que el software
**impone**, lo que **no puede garantizar** y las decisiones de diseño detrás.

## Principios

1. Nada emite láser ni mueve la máquina por accidente: cada acción pide intención explícita.
2. La **decisión de cortar es tuya**. La comprobación visual con el vídeo en vivo es obligatoria; el detector de cambios de
   escena es solo una protección adicional y **nunca decide**.
3. El estado mostrado es el real de la máquina; si no se puede confirmar, la interfaz lo dice (`unknown`) en lugar de suponer.
4. Todo es local: sin cuenta, sin nube, sin telemetría.
5. **Cerrar aviso** solo cambia lo que se muestra en pantalla. No reconoce alarmas en la M2 ni retira los mandos de parada.

## Bloqueos que aplica el servidor (en C)

| Acción | Requisitos |
|---|---|
| Medir y preparar | Confirmación «estoy frente a la M2», confirmación visual con vídeo, trazado calculado, M2 en reposo (`Idle`, sin homing ni movimiento), tapa cerrada, láser azul de 10 W calibrado, sin elevador, revisión con otra foto sin cambio de material |
| Iniciar láser | Trabajo preparado hace ≤ 3 min, nueva confirmación, nueva verificación de tapa, cabezal y posición |
| Reanudar | Volver a confirmar la posición y tapa cerrada |
| Parar | Siempre disponible mientras haya trabajo activo; cancela en la M2 y espera reposo |
| Movimiento (XY, origen) | Reposo, tapa cerrada, lectura válida de Z elevada, destino dentro de la mesa |
| Luz de guía, vibración, medición | Confirmación explícita, reposo y tapa cerrada; con la guía encendida se bloquean movimientos y preparación |
| Color: medir y preparar | Como el láser (presencia, vídeo + confirmación visual, revisión ≤ 3 min, reposo, tapa cerrada) y además cabezal `PRINT`/HANYIN, cartucho presente, tapa del cartucho retirada, 4 niveles ≥ 3 %, módulo calibrado, centro al alcance del sensor, altura medida entre 20 y 40 mm. Tras generar los datos se repite toda la comprobación antes de subir |
| Color: iniciar | Como el láser; además se vuelve a comprobar que el módulo sea el mismo y la tapa del cartucho siga retirada. No se pausa ni se reanuda |

Además:

- **Origen:** las peticiones que cambian algo exigen `Origin: http://127.0.0.1:8173` y una cabecera `X-Mesa` con la intención
  correcta. Es una defensa frente a páginas ajenas que intenten llamar al servidor local, no autenticación.
- **Escucha y `Host`:** el servidor atiende solo en `127.0.0.1:8173` y rechaza otras cabeceras `Host` (frente a ataques de
  reenlace DNS).
- **Revisión caduca:** «Medir y preparar» exige que la revisión con otra foto tenga ≤ 3 min; si no, hay que repetirla.
- **Cabecera de seguridad:** la política de contenido (CSP) impide scripts y estilos en línea o de terceros.
- **G-code verificado:** `job_lint` valida cada trabajo (potencia y rapidez máximas por modo, destinos dentro de la máquina,
  Z) antes de subirlo; los ajustes fuera de rango se rechazan.
- **Ante la duda, no actúa:** si la M2 pierde la comunicación o vuelve a reposo sin confirmar el resultado, la fase pasa a
  `unknown` y se pide comprobar el estado físico.
- **CLI:** exige `--yes` para cualquier petición que no sea `GET`.
- **Cierre del servidor:** si se cierra con un trabajo activo, **lo cancela**. Reinícialo solo con la M2 libre.

## Lo que el software NO garantiza

- **No puede garantizar la parada** si la máquina pierde la comunicación: consulta su estado físico y, si hace falta, usa
  el botón o la tapa de la M2.
- **No ve tu material.** El reconocimiento describe el tono; no distingue cartón de madera. La máscara y la pieza las
  validas tú.
- **No mide el avance real.** Porcentaje, ETA y animación son estimaciones por tiempo.
- **No sustituye una prueba** en un sobrante: los materiales de referencia son valores medidos en una M2 concreta.
- **El TLS de la máquina no se verifica**: la M2 usa una CA privada de xTool y no se fija todavía. Úsalo en una red
  confiable (por USB el enlace es directo).
- **Ventilación y humo:** un material incorrecto (PVC, cuero con cromo…) emite gases peligrosos. El software no lo detecta.

## Hábitos recomendados

- Quédate delante de la máquina mientras haya láser; nunca dejes un trabajo sin vigilar.
- Tapa cerrada y protección ocular de la propia M2 en su sitio.
- Material plano, sin riser, y la mira amarilla cayendo sobre una zona plana de la pieza al medir.
- Primera vez con un material nuevo: línea corta de prueba en un sobrante.
- No reinicies el servidor con un trabajo en marcha.
