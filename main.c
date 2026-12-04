/*
 * Tarea 3 - Sistemas Operativos (UDP)
 * Simulador de asignación de archivos en almacenamiento secundario:
 * contigua, enlazada e indexada.
 */
#include <stdio.h>
#include <stdlib.h>
#include "parametros.h"
#include "disco.h"
#include "asignacion.h"

#define MAX_PRUEBA 1000

int main(int argc, char *argv[])
{
    Parametros p;
    Disco disco;
    Archivo archivos[MAX_PRUEBA];
    int n = 0;

    obtener_parametros(argc, argv, &p);
    srand(p.semilla);

    if (p.mecanismo != CONTIGUA) {
        printf("Por ahora solo esta implementada la asignacion contigua\n");
        return EXIT_SUCCESS;
    }

    if (!disco_crear(&disco, p.tam_disco_mb, p.tam_bloque_kb)) {
        fprintf(stderr, "Error: no hay memoria para representar el disco\n");
        return EXIT_FAILURE;
    }

    /* Prueba sin tiempo: se crean archivos hasta que uno no cabe,
       se borra uno al medio y se accede a una posición de otro. */
    while (n < MAX_PRUEBA) {
        Archivo *a = &archivos[n];
        a->id = n + 1;
        a->tam_kb = p.min_kb + rand() % (p.max_kb - p.min_kb + 1);
        if (asignar_archivo(&disco, p.mecanismo, a) != ASIG_OK) {
            printf("Archivo #%d (%d KB) no cabe. Fin de la prueba.\n", a->id, a->tam_kb);
            break;
        }
        printf("Archivo #%d (%d KB): %d bloques de datos, %d indice(s)\n",
               a->id, a->tam_kb, a->n_datos, a->n_indices);
        mostrar_bloques_archivo(&disco, p.mecanismo, a);
        n++;
    }

    if (n >= 2) {
        printf("\nSe elimina el archivo #%d\n", archivos[n / 2].id);
        liberar_archivo(&disco, &archivos[n / 2]);
        archivos[n / 2] = archivos[n - 1];
        n--;

        Archivo *a = &archivos[0];
        long pos = (long)a->tam_kb * 1024 - 1;   /* último byte del archivo */
        printf("Acceso al ultimo byte (%ld) del archivo #%d\n", pos, a->id);
        ResultadoAcceso r = acceder_posicion(&disco, p.mecanismo, a, pos);
        printf("bloque logico %d -> fisico %d | accesos: %d\n",
               r.bloque_logico, r.bloque_fisico, r.accesos);
    }
    disco_mostrar_mapa(&disco);

    for (int i = 0; i < n; i++)
        liberar_archivo(&disco, &archivos[i]);
    disco_destruir(&disco);
    return EXIT_SUCCESS;
}
