/*
 * Tarea 3 - Sistemas Operativos (UDP)
 * Simulador de asignación de archivos en almacenamiento secundario:
 * contigua, enlazada e indexada.
 */
#include <stdio.h>
#include <stdlib.h>
#include "parametros.h"
#include "disco.h"

int main(int argc, char *argv[])
{
    Parametros p;
    Disco disco;

    obtener_parametros(argc, argv, &p);

    if (!disco_crear(&disco, p.tam_disco_mb, p.tam_bloque_kb)) {
        fprintf(stderr, "Error: no hay memoria para representar el disco\n");
        return EXIT_FAILURE;
    }

    /* Prueba: se ocupan y liberan algunos bloques a mano para ver el mapa */
    printf("\nDisco de %d MB con bloques de %d KB -> %d bloques (%d libres)\n",
           p.tam_disco_mb, p.tam_bloque_kb, disco.num_bloques, disco.libres);
    for (int b = 0; b < 10 && b < disco.num_bloques; b++)
        disco_ocupar(&disco, b, 1, 'D');
    if (disco.num_bloques > 12)
        disco_ocupar(&disco, 12, 2, 'I');
    disco_liberar(&disco, 3);
    printf("Despues de ocupar 0..9 y 12, y liberar 3: %d libres\n", disco.libres);
    disco_mostrar_mapa(&disco);

    disco_destruir(&disco);
    return EXIT_SUCCESS;
}
