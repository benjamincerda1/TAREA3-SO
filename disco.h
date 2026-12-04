#ifndef DISCO_H
#define DISCO_H

/* Valores especiales */
#define LIBRE       -1   /* bloque sin dueño */
#define FIN_CADENA  -1   /* puntero nulo: no hay bloque siguiente */
#define TAM_PUNTERO  4   /* bytes que ocupa un puntero a bloque (número de 32 bits) */

/*
 * Representación lógica del disco: un arreglo de bloques.
 * Para cada bloque guardamos quién lo usa, para qué, y el puntero
 * que tendría escrito adentro (solo se usa en enlazada e indexada).
 */
typedef struct {
    int   num_bloques;
    int   tam_bloque;   /* en bytes */
    int  *dueno;        /* id del archivo dueño, o LIBRE */
    char *tipo;         /* 'D' = datos, 'I' = bloque índice, '.' = libre */
    int  *siguiente;    /* puntero guardado en el bloque, o FIN_CADENA */
    int   libres;       /* contador de bloques libres */
} Disco;

int  disco_crear(Disco *d, int tam_disco_mb, int tam_bloque_kb);
void disco_destruir(Disco *d);
void disco_ocupar(Disco *d, int bloque, int id_archivo, char tipo);
void disco_liberar(Disco *d, int bloque);
void disco_mostrar_mapa(const Disco *d);

#endif
