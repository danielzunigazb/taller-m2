# Impresión a color en la M2

Para imprimir desde la interfaz, sigue la [guía de uso](../../docs/guia-de-uso.md#5-imprimir-a-color).
El generador nativo es el predeterminado; el módulo HANYIN debe estar instalado y calibrado.

En las pruebas con papel A6 se validaron la orientación, la colocación y la superposición de capas sin mover
la hoja. La calibración de posición y escala de esa máquina obtuvo un error de 0,15 mm. Consulta
[Estado](../../docs/estado.md#color-módulo-de-tinta-hanyin) para ver las pruebas y las limitaciones de la cámara.

[`calibracion_m2.json`](calibracion_m2.json) contiene los valores de referencia medidos para el ayudante
opcional bajo Wine; no se aplica como calibración a otros cabezales. El flujo web nativo lee la configuración
de la M2 durante la preparación.
