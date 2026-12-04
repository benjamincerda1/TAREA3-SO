#ifndef SIMULACION_H
#define SIMULACION_H

#include "parametros.h"

/* Corre la simulación completa con hilos y muestra las estadísticas al final.
   Retorna el código de salida del programa. */
int simulacion_ejecutar(const Parametros *p);

#endif
