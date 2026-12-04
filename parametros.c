#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include "parametros.h"
#include "asignacion.h"

#define MAX_DISCO_MB 65536       /* 64 GB */
#define MAX_BLOQUES  (1 << 22)   /* límite de bloques para no usar demasiada RAM */

const char *nombre_mecanismo(Mecanismo m)
{
    switch (m) {
    case CONTIGUA: return "contigua";
    case ENLAZADA: return "enlazada";
    default:       return "indexada";
    }
}

/* Convierte texto a entero. Retorna 0 si el texto no es un entero completo ("12abc" no sirve). */
static int leer_entero(const char *texto, long *valor)
{
    char *fin;
    errno = 0;
    long v = strtol(texto, &fin, 10);
    if (errno != 0 || fin == texto || *fin != '\0')
        return 0;
    *valor = v;
    return 1;
}

static int leer_mecanismo(const char *texto, Mecanismo *m)
{
    char t[32];
    size_t i;
    for (i = 0; texto[i] != '\0' && i < sizeof(t) - 1; i++)
        t[i] = (char)tolower((unsigned char)texto[i]);
    t[i] = '\0';

    if (strcmp(t, "contigua") == 0 || strcmp(t, "c") == 0 || strcmp(t, "1") == 0) *m = CONTIGUA;
    else if (strcmp(t, "enlazada") == 0 || strcmp(t, "e") == 0 || strcmp(t, "2") == 0) *m = ENLAZADA;
    else if (strcmp(t, "indexada") == 0 || strcmp(t, "i") == 0 || strcmp(t, "3") == 0) *m = INDEXADA;
    else return 0;
    return 1;
}

/* ---------- Validadores: retornan NULL si el valor es correcto, o el mensaje de error ---------- */

static const char *validar_disco(long mb)
{
    if (mb < 1 || mb > MAX_DISCO_MB)
        return "el tamano del disco debe estar entre 1 y 65536 MB";
    return NULL;
}

static const char *validar_bloque(long kb, long disco_mb)
{
    long disco_kb = disco_mb * 1024;
    if (kb < 1)
        return "el tamano de bloque debe ser al menos 1 KB";
    if (kb > disco_kb / 2)
        return "el bloque es demasiado grande: el disco debe tener al menos 2 bloques";
    if (disco_kb % kb != 0)
        return "el tamano del disco debe ser multiplo del tamano de bloque";
    if (disco_kb / kb > MAX_BLOQUES)
        return "demasiados bloques (max. 4194304): use un bloque mas grande";
    return NULL;
}

static const char *validar_minimo(long min_kb)
{
    if (min_kb < 1)
        return "el tamano minimo de archivo debe ser al menos 1 KB";
    return NULL;
}

/* El archivo más grande posible debe caber, al menos, en el disco vacío */
static const char *validar_maximo(long max_kb, const Parametros *p)
{
    long disco_kb = (long)p->tam_disco_mb * 1024;
    if (max_kb < p->min_kb)
        return "el tamano maximo debe ser mayor o igual al minimo";
    if (max_kb > disco_kb)
        return "el tamano maximo de archivo no puede superar el tamano del disco";

    int tam_bloque  = p->tam_bloque_kb * 1024;
    int num_bloques = (int)(disco_kb / p->tam_bloque_kb);
    int datos   = bloques_datos_necesarios(p->mecanismo, (int)max_kb, tam_bloque);
    int indices = bloques_indice_necesarios(p->mecanismo, datos, tam_bloque);
    if (datos + indices > num_bloques)
        return "el archivo maximo no cabe ni en el disco vacio (considerando punteros/indices)";
    return NULL;
}

static void mostrar_uso(const char *programa)
{
    printf("Uso:\n");
    printf("  %s                                        (modo interactivo)\n", programa);
    printf("  %s <disco_MB> <bloque_KB> <mecanismo> <min_KB> <max_KB> [semilla]\n\n", programa);
    printf("  mecanismo: contigua | enlazada | indexada  (o c/e/i, 1/2/3)\n");
    printf("  Ejemplo: %s 1 4 indexada 8 64\n", programa);
}

/* ---------- Modo interactivo ---------- */

/* Lee una línea. Si se acaba la entrada (Ctrl+D) se termina el programa. */
static void preguntar(const char *pregunta, char *buffer, int tam)
{
    printf("%s", pregunta);
    fflush(stdout);
    if (fgets(buffer, tam, stdin) == NULL) {
        printf("\nEntrada terminada. Saliendo.\n");
        exit(EXIT_FAILURE);
    }
    buffer[strcspn(buffer, "\r\n")] = '\0';
}

static void pedir_parametros_interactivo(Parametros *p)
{
    char buf[64];
    long v;
    const char *error;

    printf("=== Configuracion de la simulacion ===\n");

    do {
        preguntar("Tamano del disco (MB): ", buf, sizeof(buf));
        error = leer_entero(buf, &v) ? validar_disco(v) : "debe ingresar un numero entero";
        if (error) printf("  Error: %s\n", error);
    } while (error);
    p->tam_disco_mb = (int)v;

    do {
        preguntar("Tamano de bloque (KB): ", buf, sizeof(buf));
        error = leer_entero(buf, &v) ? validar_bloque(v, p->tam_disco_mb) : "debe ingresar un numero entero";
        if (error) printf("  Error: %s\n", error);
    } while (error);
    p->tam_bloque_kb = (int)v;

    do {
        preguntar("Mecanismo (contigua / enlazada / indexada): ", buf, sizeof(buf));
        error = leer_mecanismo(buf, &p->mecanismo) ? NULL : "opcion no valida";
        if (error) printf("  Error: %s\n", error);
    } while (error);

    do {
        preguntar("Tamano minimo de archivo (KB): ", buf, sizeof(buf));
        error = leer_entero(buf, &v) ? validar_minimo(v) : "debe ingresar un numero entero";
        if (error) printf("  Error: %s\n", error);
    } while (error);
    p->min_kb = (int)v;

    do {
        preguntar("Tamano maximo de archivo (KB): ", buf, sizeof(buf));
        error = leer_entero(buf, &v) ? validar_maximo(v, p) : "debe ingresar un numero entero";
        if (error) printf("  Error: %s\n", error);
    } while (error);
    p->max_kb = (int)v;

    p->semilla = (unsigned)time(NULL);
}

/* ---------- Modo por argumentos: si algo está mal se informa y se termina ---------- */

static void leer_parametros_argumentos(int argc, char *argv[], Parametros *p)
{
    long v;
    const char *error = NULL;

    if (argc != 6 && argc != 7) {
        printf("Error: cantidad de argumentos incorrecta.\n\n");
        mostrar_uso(argv[0]);
        exit(EXIT_FAILURE);
    }

    if (!leer_entero(argv[1], &v)) error = "tamano de disco: debe ser un numero entero";
    else if ((error = validar_disco(v)) == NULL) p->tam_disco_mb = (int)v;

    if (!error) {
        if (!leer_entero(argv[2], &v)) error = "tamano de bloque: debe ser un numero entero";
        else if ((error = validar_bloque(v, p->tam_disco_mb)) == NULL) p->tam_bloque_kb = (int)v;
    }
    if (!error && !leer_mecanismo(argv[3], &p->mecanismo))
        error = "mecanismo no valido (use contigua, enlazada o indexada)";
    if (!error) {
        if (!leer_entero(argv[4], &v)) error = "tamano minimo: debe ser un numero entero";
        else if ((error = validar_minimo(v)) == NULL) p->min_kb = (int)v;
    }
    if (!error) {
        if (!leer_entero(argv[5], &v)) error = "tamano maximo: debe ser un numero entero";
        else if ((error = validar_maximo(v, p)) == NULL) p->max_kb = (int)v;
    }

    p->semilla = (unsigned)time(NULL);
    if (!error && argc == 7) {
        if (!leer_entero(argv[6], &v) || v < 0) error = "la semilla debe ser un entero no negativo";
        else p->semilla = (unsigned)v;
    }

    if (error) {
        printf("Error: %s\n\n", error);
        mostrar_uso(argv[0]);
        exit(EXIT_FAILURE);
    }
}

void obtener_parametros(int argc, char *argv[], Parametros *p)
{
    if (argc == 1)
        pedir_parametros_interactivo(p);
    else
        leer_parametros_argumentos(argc, argv, p);
}
