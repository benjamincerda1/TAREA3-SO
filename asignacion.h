#ifndef ASIGNACION_H
#define ASIGNACION_H

#include "disco.h"
#include "parametros.h"

/* Entrada del "directorio": todo lo que el simulador sabe de un archivo */
typedef struct {
    int  id;
    int  tam_kb;
    int  inicio;      /* contigua: primer bloque | enlazada: primer bloque de la cadena
                         | indexada: primer bloque índice */
    int  n_datos;     /* bloques de datos */
    int  n_indices;   /* bloques índice (solo indexada, si no 0) */
    int *datos;       /* bloques de datos en orden lógico (seguimiento del archivo) */
    int *indices;     /* bloques índice en orden (solo indexada) */
} Archivo;

typedef enum { ASIG_OK, ASIG_SIN_ESPACIO, ASIG_FRAGMENTACION, ASIG_SIN_MEMORIA } ResultadoAsignacion;

typedef struct {
    int bloque_logico;
    int bloque_fisico;
    int accesos;      /* lecturas de disco necesarias para llegar al bloque */
} ResultadoAcceso;

int  bytes_datos_por_bloque(Mecanismo m, int tam_bloque);
int  bloques_datos_necesarios(Mecanismo m, int tam_kb, int tam_bloque);
int  bloques_indice_necesarios(Mecanismo m, int n_datos, int tam_bloque);

ResultadoAsignacion asignar_archivo(Disco *d, Mecanismo m, Archivo *a);
void liberar_archivo(Disco *d, Archivo *a);
ResultadoAcceso acceder_posicion(const Disco *d, Mecanismo m, const Archivo *a, long posicion);
void mostrar_bloques_archivo(const Disco *d, Mecanismo m, const Archivo *a);

#endif
