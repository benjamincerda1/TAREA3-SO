/*
 * Tarea 3 - Sistemas Operativos (UDP)
 * Simulador de asignación de archivos en almacenamiento secundario:
 * contigua, enlazada e indexada.
 */
#include <stdlib.h>
#include "parametros.h"
#include "simulacion.h"

int main(int argc, char *argv[])
{
    Parametros p;

    obtener_parametros(argc, argv, &p);
    srand(p.semilla);

    return simulacion_ejecutar(&p);
}
