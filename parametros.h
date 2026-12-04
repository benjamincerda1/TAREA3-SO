#ifndef PARAMETROS_H
#define PARAMETROS_H

typedef enum { CONTIGUA, ENLAZADA, INDEXADA } Mecanismo;

typedef struct {
    int       tam_disco_mb;
    int       tam_bloque_kb;
    Mecanismo mecanismo;
    int       min_kb;        /* rango de tamaños de los archivos generados */
    int       max_kb;
    unsigned  semilla;       /* semilla de rand() */
} Parametros;

const char *nombre_mecanismo(Mecanismo m);

/* Lee los parámetros por argumentos o, si no hay argumentos, de forma interactiva.
   Si algo es inválido: en modo argumentos termina el programa, en modo interactivo vuelve a preguntar. */
void obtener_parametros(int argc, char *argv[], Parametros *p);

#endif
