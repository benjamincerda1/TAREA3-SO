/*
 * Tarea 3 - Sistemas Operativos (UDP)
 * Simulador de asignación de archivos en almacenamiento secundario:
 * contigua, enlazada e indexada.
 */
#include <stdio.h>
#include <stdlib.h>
#include "parametros.h"

int main(int argc, char *argv[])
{
    Parametros p;

    obtener_parametros(argc, argv, &p);

    /* Por ahora solo se muestran los parámetros leídos */
    printf("\nParametros validos:\n");
    printf("  disco     : %d MB\n", p.tam_disco_mb);
    printf("  bloque    : %d KB\n", p.tam_bloque_kb);
    printf("  mecanismo : %s\n", nombre_mecanismo(p.mecanismo));
    printf("  archivos  : %d a %d KB\n", p.min_kb, p.max_kb);
    printf("  semilla   : %u\n", p.semilla);
    return EXIT_SUCCESS;
}
