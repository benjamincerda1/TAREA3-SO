#include <stdio.h>
#include <stdlib.h>
#include "asignacion.h"

#define MAX_MOSTRAR 10   /* cuántos bloques se imprimen como máximo en las listas */

/* Bytes de datos del archivo que caben en un bloque.
   En enlazada cada bloque pierde TAM_PUNTERO bytes para apuntar al siguiente. */
int bytes_datos_por_bloque(Mecanismo m, int tam_bloque)
{
    if (m == ENLAZADA)
        return tam_bloque - TAM_PUNTERO;
    return tam_bloque;
}

/* Bloques de datos = techo(tamaño / bytes útiles por bloque) */
int bloques_datos_necesarios(Mecanismo m, int tam_kb, int tam_bloque)
{
    long bytes = (long)tam_kb * 1024;
    int util = bytes_datos_por_bloque(m, tam_bloque);
    return (int)((bytes + util - 1) / util);
}

/*
 * Solo en indexada. Un bloque índice guarda tam_bloque / TAM_PUNTERO punteros.
 * El último puntero se reserva para enlazar con el siguiente bloque índice
 * (esquema enlazado de bloques índice), así que cada uno apunta a (P - 1) bloques de datos.
 */
int bloques_indice_necesarios(Mecanismo m, int n_datos, int tam_bloque)
{
    if (m != INDEXADA)
        return 0;
    int punteros_datos = tam_bloque / TAM_PUNTERO - 1;
    return (n_datos + punteros_datos - 1) / punteros_datos;
}

/* ---------------- Funciones auxiliares de búsqueda ---------------- */

/* First-fit: primer tramo de n bloques libres seguidos. Retorna el inicio o -1. */
static int buscar_hueco_contiguo(const Disco *d, int n)
{
    int inicio = 0, largo = 0;

    for (int b = 0; b < d->num_bloques; b++) {
        if (d->dueno[b] == LIBRE) {
            if (largo == 0)
                inicio = b;
            largo++;
            if (largo == n)
                return inicio;
        } else {
            largo = 0;
        }
    }
    return -1;
}

/*
 * Toma n bloques libres cualquiera (no necesitan estar juntos).
 * Se parte desde una posición aleatoria y se recorre el disco en forma circular,
 * para simular que el SO no garantiza que los bloques queden seguidos.
 */
static void tomar_bloques_libres(const Disco *d, int n, int *salida)
{
    int partida = rand() % d->num_bloques;
    int k = 0;

    for (int i = 0; i < d->num_bloques && k < n; i++) {
        int b = (partida + i) % d->num_bloques;
        if (d->dueno[b] == LIBRE)
            salida[k++] = b;
    }
}

/* ---------------- Asignación ---------------- */

static void asignar_contigua(Disco *d, Archivo *a, int inicio)
{
    a->inicio = inicio;
    for (int i = 0; i < a->n_datos; i++) {
        a->datos[i] = inicio + i;
        disco_ocupar(d, inicio + i, a->id, 'D');
    }
}

static void asignar_enlazada(Disco *d, Archivo *a)
{
    tomar_bloques_libres(d, a->n_datos, a->datos);

    for (int i = 0; i < a->n_datos; i++)
        disco_ocupar(d, a->datos[i], a->id, 'D');

    /* Cada bloque guarda el puntero al siguiente; el último queda en FIN_CADENA */
    for (int i = 0; i < a->n_datos - 1; i++)
        d->siguiente[a->datos[i]] = a->datos[i + 1];

    a->inicio = a->datos[0];
}

static int asignar_indexada(Disco *d, Archivo *a)
{
    int total = a->n_indices + a->n_datos;
    int *bloques = malloc(total * sizeof(int));
    if (bloques == NULL)
        return 0;

    tomar_bloques_libres(d, total, bloques);

    /* Los primeros bloques obtenidos serán índices y el resto datos */
    for (int i = 0; i < a->n_indices; i++) {
        a->indices[i] = bloques[i];
        disco_ocupar(d, bloques[i], a->id, 'I');
    }
    for (int i = 0; i < a->n_datos; i++) {
        a->datos[i] = bloques[a->n_indices + i];
        disco_ocupar(d, a->datos[i], a->id, 'D');
    }

    /* El último puntero de cada bloque índice apunta al siguiente bloque índice */
    for (int i = 0; i < a->n_indices - 1; i++)
        d->siguiente[a->indices[i]] = a->indices[i + 1];

    a->inicio = a->indices[0];
    free(bloques);
    return 1;
}

/*
 * Intenta ubicar el archivo a->tam_kb en el disco.
 * Si no se puede, el disco queda intacto y se indica el motivo.
 */
ResultadoAsignacion asignar_archivo(Disco *d, Mecanismo m, Archivo *a)
{
    a->n_datos   = bloques_datos_necesarios(m, a->tam_kb, d->tam_bloque);
    a->n_indices = bloques_indice_necesarios(m, a->n_datos, d->tam_bloque);
    a->datos     = NULL;
    a->indices   = NULL;

    int total = a->n_datos + a->n_indices;
    if (total > d->libres)
        return ASIG_SIN_ESPACIO;

    int inicio = 0;
    if (m == CONTIGUA) {
        inicio = buscar_hueco_contiguo(d, a->n_datos);
        if (inicio < 0)
            return ASIG_FRAGMENTACION;   /* hay espacio total, pero ningún hueco alcanza */
    }

    a->datos = malloc(a->n_datos * sizeof(int));
    if (a->n_indices > 0)
        a->indices = malloc(a->n_indices * sizeof(int));
    if (a->datos == NULL || (a->n_indices > 0 && a->indices == NULL)) {
        free(a->datos);
        free(a->indices);
        return ASIG_SIN_MEMORIA;
    }

    if (m == CONTIGUA)
        asignar_contigua(d, a, inicio);
    else if (m == ENLAZADA)
        asignar_enlazada(d, a);
    else if (!asignar_indexada(d, a))
        return ASIG_SIN_MEMORIA;

    return ASIG_OK;
}

/* Devuelve al disco todos los bloques del archivo (datos e índices) */
void liberar_archivo(Disco *d, Archivo *a)
{
    for (int i = 0; i < a->n_datos; i++)
        disco_liberar(d, a->datos[i]);
    for (int i = 0; i < a->n_indices; i++)
        disco_liberar(d, a->indices[i]);

    free(a->datos);
    free(a->indices);
    a->datos = NULL;
    a->indices = NULL;
}

/* ---------------- Acceso a una posición lógica ---------------- */

/* Imprime un paso del recorrido, cortando la lista si es muy larga */
static void mostrar_paso(int paso, int bloque, int total_pasos)
{
    if (paso < MAX_MOSTRAR - 1 || paso == total_pasos - 1) {
        printf("%s%d", paso == 0 ? "" : " -> ", bloque);
    } else if (paso == MAX_MOSTRAR - 1) {
        printf(" -> ... (%d bloques mas)", total_pasos - MAX_MOSTRAR);
    }
}

/*
 * Localiza el bloque físico que contiene el byte "posicion" del archivo,
 * usando SOLO lo que el mecanismo permite saber (inicio + punteros del disco),
 * y cuenta cuántas lecturas de disco fueron necesarias.
 */
ResultadoAcceso acceder_posicion(const Disco *d, Mecanismo m, const Archivo *a, long posicion)
{
    ResultadoAcceso r;
    int util = bytes_datos_por_bloque(m, d->tam_bloque);
    r.bloque_logico = (int)(posicion / util);

    printf("         recorrido: ");

    if (m == CONTIGUA) {
        /* Cálculo directo: inicio + bloque lógico. Una sola lectura. */
        r.bloque_fisico = a->inicio + r.bloque_logico;
        r.accesos = 1;
        printf("%d (calculo directo: inicio %d + %d)", r.bloque_fisico, a->inicio, r.bloque_logico);

    } else if (m == ENLAZADA) {
        /* Hay que leer la cadena desde el primer bloque, siguiendo los punteros. */
        int total_pasos = r.bloque_logico + 1;
        int actual = a->inicio;
        mostrar_paso(0, actual, total_pasos);
        for (int i = 1; i < total_pasos; i++) {
            actual = d->siguiente[actual];   /* puntero leído del bloque anterior */
            mostrar_paso(i, actual, total_pasos);
        }
        r.bloque_fisico = actual;
        r.accesos = total_pasos;

    } else {
        /* Se leen bloques índice hasta llegar al que tiene el puntero, y luego el dato. */
        int punteros_datos = d->tam_bloque / TAM_PUNTERO - 1;
        int indice_num = r.bloque_logico / punteros_datos;   /* qué bloque índice */
        int entrada    = r.bloque_logico % punteros_datos;   /* qué entrada dentro de él */

        int actual = a->inicio;
        printf("indice[%d]", actual);
        for (int i = 0; i < indice_num; i++) {
            actual = d->siguiente[actual];
            printf(" -> indice[%d]", actual);
        }
        /* El bloque índice número k contiene las entradas datos[k*P' .. k*P'+P'-1] */
        r.bloque_fisico = a->datos[indice_num * punteros_datos + entrada];
        r.accesos = indice_num + 2;   /* (indice_num + 1) índices + 1 bloque de datos */
        printf(" -> entrada %d -> dato %d", entrada, r.bloque_fisico);
    }

    printf("\n");
    return r;
}

/* ---------------- Mostrar ubicación de un archivo ---------------- */

static void mostrar_lista(const int *bloques, int n, const char *separador)
{
    for (int i = 0; i < n && i < MAX_MOSTRAR; i++)
        printf("%s%d", i == 0 ? "" : separador, bloques[i]);
    if (n > MAX_MOSTRAR)
        printf("%s... (+%d)", separador, n - MAX_MOSTRAR);
}

void mostrar_bloques_archivo(const Disco *d, Mecanismo m, const Archivo *a)
{
    (void)d;
    printf("         ubicacion: ");
    if (m == CONTIGUA) {
        printf("bloques %d..%d (inicio=%d, largo=%d)",
               a->inicio, a->inicio + a->n_datos - 1, a->inicio, a->n_datos);
    } else if (m == ENLAZADA) {
        printf("cadena ");
        mostrar_lista(a->datos, a->n_datos, " -> ");
        printf(" -> FIN");
    } else {
        printf("indice(s) [");
        mostrar_lista(a->indices, a->n_indices, ", ");
        printf("] datos [");
        mostrar_lista(a->datos, a->n_datos, ", ");
        printf("]");
    }
    printf("\n");
}
