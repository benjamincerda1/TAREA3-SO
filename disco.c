#include <stdio.h>
#include <stdlib.h>
#include "disco.h"

/* Crea el disco y marca todos los bloques como libres. Retorna 0 si falla la memoria. */
int disco_crear(Disco *d, int tam_disco_mb, int tam_bloque_kb)
{
    d->tam_bloque  = tam_bloque_kb * 1024;
    d->num_bloques = (tam_disco_mb * 1024) / tam_bloque_kb;
    d->libres      = d->num_bloques;

    d->dueno     = malloc(d->num_bloques * sizeof(int));
    d->tipo      = malloc(d->num_bloques * sizeof(char));
    d->siguiente = malloc(d->num_bloques * sizeof(int));
    if (d->dueno == NULL || d->tipo == NULL || d->siguiente == NULL) {
        disco_destruir(d);
        return 0;
    }

    for (int b = 0; b < d->num_bloques; b++) {
        d->dueno[b]     = LIBRE;
        d->tipo[b]      = '.';
        d->siguiente[b] = FIN_CADENA;
    }
    return 1;
}

void disco_destruir(Disco *d)
{
    free(d->dueno);
    free(d->tipo);
    free(d->siguiente);
    d->dueno = NULL;
    d->tipo = NULL;
    d->siguiente = NULL;
}

void disco_ocupar(Disco *d, int bloque, int id_archivo, char tipo)
{
    d->dueno[bloque]     = id_archivo;
    d->tipo[bloque]      = tipo;
    d->siguiente[bloque] = FIN_CADENA;
    d->libres--;
}

void disco_liberar(Disco *d, int bloque)
{
    d->dueno[bloque]     = LIBRE;
    d->tipo[bloque]      = '.';
    d->siguiente[bloque] = FIN_CADENA;
    d->libres++;
}

/*
 * Fragmentación externa = espacio libre que NO está en el hueco más grande.
 *
 *     frag = (1 - mayor_hueco / bloques_libres) * 100
 *
 * 0%   -> todo el espacio libre está junto (ideal).
 * ~100% -> el espacio libre está muy repartido en huecos pequeños.
 */
InfoFragmentacion disco_fragmentacion(const Disco *d)
{
    InfoFragmentacion info = {0, 0, 0.0};
    int largo_actual = 0;

    for (int b = 0; b < d->num_bloques; b++) {
        if (d->dueno[b] == LIBRE) {
            if (largo_actual == 0)
                info.huecos++;          /* empieza un hueco nuevo */
            largo_actual++;
            if (largo_actual > info.mayor_hueco)
                info.mayor_hueco = largo_actual;
        } else {
            largo_actual = 0;
        }
    }

    if (d->libres > 0)
        info.porcentaje = (1.0 - (double)info.mayor_hueco / d->libres) * 100.0;
    return info;
}

/*
 * Dibuja el disco con un carácter por bloque (solo si es pequeño, para que se lea).
 * '.' libre, letra/número = bloque de datos del archivo, '#' = bloque índice.
 */
void disco_mostrar_mapa(const Disco *d)
{
    const char *simbolos = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    const int por_linea = 64;

    if (d->num_bloques > 1024) {
        printf("         (mapa omitido: el disco tiene %d bloques, se dibuja con 1024 o menos)\n",
               d->num_bloques);
        return;
    }

    printf("         Mapa del disco ('.' libre, letra = datos del archivo id%%62, '#' = bloque indice)\n");
    for (int b = 0; b < d->num_bloques; b++) {
        if (b % por_linea == 0)
            printf("         %5d | ", b);

        char c;
        if (d->dueno[b] == LIBRE)
            c = '.';
        else if (d->tipo[b] == 'I')
            c = '#';
        else
            c = simbolos[d->dueno[b] % 62];
        putchar(c);

        if (b % por_linea == por_linea - 1 || b == d->num_bloques - 1)
            putchar('\n');
    }
}
