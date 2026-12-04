/*
 * Simulación concurrente.
 *
 * Hilos:
 *   - creador    : crea un archivo cada 2 s (desde t = 0)
 *   - eliminador : elimina un archivo aleatorio cada 5 s (desde t = 30)
 *   - accesador  : accede a una posición lógica aleatoria cada 5 s (desde t = 30)
 *   - principal  : supervisa; espera a que la simulación termine o a que llegue Ctrl+C
 *
 * Todo el estado compartido (disco, tabla de archivos, estadísticas, registro) se
 * protege con un solo mutex. Para dormir, cada hilo usa pthread_cond_timedwait sobre
 * "cond_fin": así espera hasta su próximo segundo, pero si la simulación termina antes
 * (pthread_cond_broadcast) se despierta de inmediato en vez de quedarse durmiendo.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include "simulacion.h"
#include "disco.h"
#include "asignacion.h"

/* Duración de un "segundo" de simulación en ms. Siempre 1000;
   solo se cambia al compilar para pruebas rápidas (make rapido). */
#ifndef TICK_MS
#define TICK_MS 1000
#endif

#define PERIODO_CREACION    2   /* crear un archivo cada 2 s */
#define INICIO_EVENTOS     30   /* desde el segundo 30 ... */
#define PERIODO_EVENTOS     5   /* ... eliminar y acceder cada 5 s */
#define ARCHIVO_REGISTRO "registro_fragmentacion.csv"

typedef enum { FIN_SIN_ESPACIO, FIN_FRAGMENTACION, FIN_SIN_MEMORIA, FIN_USUARIO } MotivoFin;

typedef struct {
    int    creados;
    int    eliminados;
    int    accesos_realizados;
    long   suma_accesos;
    int    min_accesos;
    int    max_accesos;
    int    muestras_frag;
    double suma_frag;
    double max_frag;
} Estadisticas;

/* ===================== Estado compartido (protegido por "mutex") ===================== */

static const Parametros *param;
static Disco         disco;
static Archivo     **archivos = NULL;   /* archivos vigentes en el disco */
static int           n_archivos = 0;
static int           capacidad_archivos = 0;
static int           siguiente_id = 1;
static Estadisticas  stats;
static FILE         *registro = NULL;

static int           activa = 1;        /* 1 mientras la simulación corre */
static MotivoFin     motivo_fin = FIN_USUARIO;
static int           fallo_tam_kb = 0;  /* archivo que no cupo (para el resumen) */
static int           fallo_bloques = 0;

static pthread_mutex_t mutex    = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cond_fin = PTHREAD_COND_INITIALIZER;
static struct timespec t_inicio;

/* Ctrl+C: el manejador solo levanta esta bandera (es lo único seguro dentro de un handler) */
static volatile sig_atomic_t ctrl_c = 0;

static void manejar_sigint(int sig)
{
    (void)sig;
    ctrl_c = 1;
}

/* ===================== Manejo del tiempo ===================== */

static struct timespec sumar_ms(struct timespec base, long ms)
{
    base.tv_sec  += ms / 1000;
    base.tv_nsec += (ms % 1000) * 1000000L;
    if (base.tv_nsec >= 1000000000L) {
        base.tv_sec++;
        base.tv_nsec -= 1000000000L;
    }
    return base;
}

static int segundos_transcurridos(void)
{
    struct timespec ahora;
    clock_gettime(CLOCK_REALTIME, &ahora);
    long ms = (ahora.tv_sec - t_inicio.tv_sec) * 1000L
            + (ahora.tv_nsec - t_inicio.tv_nsec) / 1000000L;
    return (int)(ms / TICK_MS);
}

/*
 * Duerme hasta el segundo "seg" de la simulación (medido desde t_inicio, así no se acumula
 * desfase) o hasta que la simulación termine. Se llama con el mutex tomado:
 * pthread_cond_timedwait lo suelta mientras espera y lo vuelve a tomar al despertar.
 * Retorna 1 si la simulación sigue activa.
 */
static int esperar_hasta(int seg)
{
    struct timespec limite = sumar_ms(t_inicio, (long)seg * TICK_MS);

    while (activa) {
        if (pthread_cond_timedwait(&cond_fin, &mutex, &limite) == ETIMEDOUT)
            break;   /* llegó la hora */
        /* si no fue timeout: o terminó la simulación, o fue un despertar espurio -> se revisa de nuevo */
    }
    return activa;
}

/* Marca el fin y despierta a todos los hilos que estén esperando. Se llama con el mutex tomado. */
static void terminar_simulacion(MotivoFin motivo)
{
    if (!activa)
        return;
    activa = 0;
    motivo_fin = motivo;
    pthread_cond_broadcast(&cond_fin);
}

/* ===================== Tabla de archivos ===================== */

static void agregar_archivo(Archivo *a)
{
    if (n_archivos == capacidad_archivos) {
        int nueva = capacidad_archivos == 0 ? 16 : capacidad_archivos * 2;
        Archivo **tmp = realloc(archivos, nueva * sizeof(Archivo *));
        if (tmp == NULL) {
            fprintf(stderr, "Error: sin memoria para la tabla de archivos\n");
            exit(EXIT_FAILURE);
        }
        archivos = tmp;
        capacidad_archivos = nueva;
    }
    archivos[n_archivos++] = a;
}

/* Saca el archivo de la posición i (se reemplaza por el último, el orden no importa) */
static Archivo *quitar_archivo(int i)
{
    Archivo *a = archivos[i];
    archivos[i] = archivos[n_archivos - 1];
    n_archivos--;
    return a;
}

/* ===================== Registro de fragmentación ===================== */

static void mostrar_estado(void)
{
    InfoFragmentacion f = disco_fragmentacion(&disco);
    printf("         estado: libres %d/%d bloques (%.1f%%) | huecos %d | mayor hueco %d | frag. externa %.1f%%\n",
           disco.libres, disco.num_bloques, 100.0 * disco.libres / disco.num_bloques,
           f.huecos, f.mayor_hueco, f.porcentaje);
}

/* Guarda una muestra de la fragmentación externa (en las estadísticas y en el CSV) */
static void registrar_fragmentacion(int t, const char *evento)
{
    InfoFragmentacion f = disco_fragmentacion(&disco);

    stats.muestras_frag++;
    stats.suma_frag += f.porcentaje;
    if (f.porcentaje > stats.max_frag)
        stats.max_frag = f.porcentaje;

    if (registro != NULL) {
        fprintf(registro, "%d,%s,%d,%d,%d,%d,%.2f\n", t, evento, n_archivos,
                disco.libres, f.huecos, f.mayor_hueco, f.porcentaje);
        fflush(registro);
    }
}

/* ===================== Eventos (siempre se ejecutan con el mutex tomado) ===================== */

static void evento_crear(int t)
{
    Archivo *a = malloc(sizeof(Archivo));
    if (a == NULL) {
        terminar_simulacion(FIN_SIN_MEMORIA);
        return;
    }
    a->id = siguiente_id;
    a->tam_kb = param->min_kb + rand() % (param->max_kb - param->min_kb + 1);

    ResultadoAsignacion r = asignar_archivo(&disco, param->mecanismo, a);
    if (r != ASIG_OK) {
        fallo_tam_kb  = a->tam_kb;
        fallo_bloques = a->n_datos + a->n_indices;
        printf("[t=%3ds] CREAR    archivo #%d (%d KB) necesita %d bloques -> NO SE PUDO ASIGNAR\n",
               t, a->id, a->tam_kb, fallo_bloques);
        free(a);
        if (r == ASIG_SIN_ESPACIO)        terminar_simulacion(FIN_SIN_ESPACIO);
        else if (r == ASIG_FRAGMENTACION) terminar_simulacion(FIN_FRAGMENTACION);
        else                              terminar_simulacion(FIN_SIN_MEMORIA);
        return;
    }

    siguiente_id++;
    agregar_archivo(a);
    stats.creados++;

    printf("[t=%3ds] CREAR    archivo #%d | %d KB -> %d bloques", t, a->id, a->tam_kb, a->n_datos);
    if (param->mecanismo == INDEXADA)
        printf(" de datos + %d indice(s)", a->n_indices);
    else if (param->mecanismo == ENLAZADA)
        printf(" (%d B de punteros)", a->n_datos * TAM_PUNTERO);
    printf("\n");

    mostrar_bloques_archivo(&disco, param->mecanismo, a);
    registrar_fragmentacion(t, "creacion");
    mostrar_estado();
}

static void evento_eliminar(int t)
{
    if (n_archivos == 0) {
        printf("[t=%3ds] ELIMINAR (no hay archivos en el disco)\n", t);
        return;
    }

    Archivo *a = quitar_archivo(rand() % n_archivos);
    printf("[t=%3ds] ELIMINAR archivo #%d (%d KB) -> se liberan %d bloques\n",
           t, a->id, a->tam_kb, a->n_datos + a->n_indices);
    mostrar_bloques_archivo(&disco, param->mecanismo, a);

    liberar_archivo(&disco, a);
    free(a);
    stats.eliminados++;

    registrar_fragmentacion(t, "eliminacion");
    mostrar_estado();
    disco_mostrar_mapa(&disco);
}

static void evento_acceder(int t)
{
    if (n_archivos == 0) {
        printf("[t=%3ds] ACCESO   (no hay archivos en el disco)\n", t);
        return;
    }

    Archivo *a = archivos[rand() % n_archivos];
    long tam_bytes = (long)a->tam_kb * 1024;
    /* Byte al azar dentro del archivo. Se combinan dos rand() porque un archivo
       grande puede tener más bytes que RAND_MAX. */
    long posicion = ((long)rand() * RAND_MAX + rand()) % tam_bytes;

    printf("[t=%3ds] ACCESO   archivo #%d (%d KB) -> posicion logica %ld (byte)\n",
           t, a->id, a->tam_kb, posicion);

    ResultadoAcceso r = acceder_posicion(&disco, param->mecanismo, a, posicion);

    printf("         bloque logico %d -> bloque fisico %d | accesos a disco: %d\n",
           r.bloque_logico, r.bloque_fisico, r.accesos);

    stats.accesos_realizados++;
    stats.suma_accesos += r.accesos;
    if (stats.accesos_realizados == 1 || r.accesos < stats.min_accesos)
        stats.min_accesos = r.accesos;
    if (r.accesos > stats.max_accesos)
        stats.max_accesos = r.accesos;
}

/* ===================== Hilos ===================== */

/* Cada hilo toma el mutex una vez y solo lo suelta mientras duerme en esperar_hasta() */

static void *hilo_creador(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mutex);
    for (int seg = 0; esperar_hasta(seg); seg += PERIODO_CREACION)
        evento_crear(seg);
    pthread_mutex_unlock(&mutex);
    return NULL;
}

static void *hilo_eliminador(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mutex);
    for (int seg = INICIO_EVENTOS; esperar_hasta(seg); seg += PERIODO_EVENTOS)
        evento_eliminar(seg);
    pthread_mutex_unlock(&mutex);
    return NULL;
}

static void *hilo_accesador(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mutex);
    for (int seg = INICIO_EVENTOS; esperar_hasta(seg); seg += PERIODO_EVENTOS)
        evento_acceder(seg);
    pthread_mutex_unlock(&mutex);
    return NULL;
}

/* ===================== Estadísticas finales ===================== */

static void mostrar_estadisticas(int t_final)
{
    long datos = 0, indices = 0, bytes_utiles = 0;
    for (int i = 0; i < n_archivos; i++) {
        datos   += archivos[i]->n_datos;
        indices += archivos[i]->n_indices;
        bytes_utiles += (long)archivos[i]->tam_kb * 1024;
    }

    long ocupados = disco.num_bloques - disco.libres;
    long bytes_punteros = 0;
    if (param->mecanismo == ENLAZADA)
        bytes_punteros = datos * TAM_PUNTERO;           /* un puntero por bloque de datos */
    else if (param->mecanismo == INDEXADA)
        bytes_punteros = indices * disco.tam_bloque;    /* bloques índice completos */

    /* Fragmentación interna: espacio sobrante en el último bloque de cada archivo */
    long capacidad_datos = datos * bytes_datos_por_bloque(param->mecanismo, disco.tam_bloque);
    long frag_interna = capacidad_datos - bytes_utiles;

    InfoFragmentacion f = disco_fragmentacion(&disco);
    double total_kb = (double)disco.num_bloques * disco.tam_bloque / 1024.0;

    printf("\n================= ESTADISTICAS FINALES =================\n");
    printf("Mecanismo                  : %s\n", nombre_mecanismo(param->mecanismo));
    printf("Disco                      : %d MB, bloques de %d KB -> %d bloques\n",
           param->tam_disco_mb, param->tam_bloque_kb, disco.num_bloques);
    printf("Tiempo simulado            : %d s\n", t_final);

    printf("\n-- Motivo de termino --\n");
    if (motivo_fin == FIN_SIN_ESPACIO)
        printf("No hay espacio: el archivo #%d (%d KB) necesitaba %d bloques y quedaban %d libres.\n",
               siguiente_id, fallo_tam_kb, fallo_bloques, disco.libres);
    else if (motivo_fin == FIN_FRAGMENTACION)
        printf("Fragmentacion externa: el archivo #%d (%d KB) necesitaba %d bloques seguidos;\n"
               "habia %d libres en total, pero el hueco mas grande era de %d.\n",
               siguiente_id, fallo_tam_kb, fallo_bloques, disco.libres, f.mayor_hueco);
    else if (motivo_fin == FIN_SIN_MEMORIA)
        printf("Error de memoria del simulador.\n");
    else
        printf("Simulacion interrumpida por el usuario (Ctrl+C).\n");

    printf("\n-- Archivos --\n");
    printf("Creados                    : %d\n", stats.creados);
    printf("Eliminados                 : %d\n", stats.eliminados);
    printf("En disco al terminar       : %d\n", n_archivos);

    printf("\n-- Utilizacion del disco --\n");
    printf("Bloques ocupados           : %ld / %d (%.2f%%)\n",
           ocupados, disco.num_bloques, 100.0 * ocupados / disco.num_bloques);
    printf("  de datos                 : %ld\n", datos);
    printf("  indice                   : %ld\n", indices);
    printf("Bloques libres             : %d (%.2f%%)\n",
           disco.libres, 100.0 * disco.libres / disco.num_bloques);
    printf("Datos reales de archivos   : %.2f KB (%.2f%% del disco)\n",
           bytes_utiles / 1024.0, 100.0 * (bytes_utiles / 1024.0) / total_kb);
    printf("Espacio en punteros/indices: %.2f KB\n", bytes_punteros / 1024.0);
    printf("Fragmentacion interna      : %.2f KB\n", frag_interna / 1024.0);

    printf("\n-- Fragmentacion externa --\n");
    printf("Final                      : %.2f%% (%d huecos, mayor hueco %d bloques)\n",
           f.porcentaje, f.huecos, f.mayor_hueco);
    if (stats.muestras_frag > 0)
        printf("Promedio / maxima          : %.2f%% / %.2f%% (%d muestras, ver %s)\n",
               stats.suma_frag / stats.muestras_frag, stats.max_frag,
               stats.muestras_frag, ARCHIVO_REGISTRO);
    if (param->mecanismo != CONTIGUA)
        printf("(en %s no impide asignar: los bloques no necesitan estar seguidos)\n",
               nombre_mecanismo(param->mecanismo));

    printf("\n-- Accesos a posiciones logicas --\n");
    printf("Accesos simulados          : %d\n", stats.accesos_realizados);
    if (stats.accesos_realizados > 0)
        printf("Lecturas de disco por acceso: promedio %.2f | min %d | max %d\n",
               (double)stats.suma_accesos / stats.accesos_realizados,
               stats.min_accesos, stats.max_accesos);
    printf("=========================================================\n");
}

static void liberar_todo(void)
{
    for (int i = 0; i < n_archivos; i++) {
        free(archivos[i]->datos);
        free(archivos[i]->indices);
        free(archivos[i]);
    }
    free(archivos);
    disco_destruir(&disco);
    if (registro != NULL)
        fclose(registro);
}

/* ===================== Programa de la simulación ===================== */

static void mostrar_encabezado(void)
{
    printf("\n=== Simulacion: asignacion %s ===\n", nombre_mecanismo(param->mecanismo));
    printf("Disco %d MB | bloque %d KB (%d B) | %d bloques | archivos de %d a %d KB | semilla %u\n",
           param->tam_disco_mb, param->tam_bloque_kb, disco.tam_bloque, disco.num_bloques,
           param->min_kb, param->max_kb, param->semilla);
    if (param->mecanismo == ENLAZADA)
        printf("Cada bloque guarda un puntero de %d B -> %d B de datos por bloque\n",
               TAM_PUNTERO, disco.tam_bloque - TAM_PUNTERO);
    else if (param->mecanismo == INDEXADA)
        printf("Cada bloque indice guarda %d punteros (%d a datos + 1 al siguiente indice)\n",
               disco.tam_bloque / TAM_PUNTERO, disco.tam_bloque / TAM_PUNTERO - 1);
    printf("Hilos: creador (cada %d s) | eliminador y accesador (cada %d s desde t=%d s) | Ctrl+C para terminar\n\n",
           PERIODO_CREACION, PERIODO_EVENTOS, INICIO_EVENTOS);
}

int simulacion_ejecutar(const Parametros *p)
{
    param = p;

    if (!disco_crear(&disco, p->tam_disco_mb, p->tam_bloque_kb)) {
        fprintf(stderr, "Error: no hay memoria para representar el disco\n");
        return EXIT_FAILURE;
    }

    registro = fopen(ARCHIVO_REGISTRO, "w");
    if (registro != NULL)
        fprintf(registro, "segundo,evento,archivos,bloques_libres,huecos,mayor_hueco,frag_externa_pct\n");
    else
        printf("Aviso: no se pudo crear %s, se sigue sin registro en archivo.\n", ARCHIVO_REGISTRO);

    mostrar_encabezado();
    signal(SIGINT, manejar_sigint);
    clock_gettime(CLOCK_REALTIME, &t_inicio);

    pthread_t creador, eliminador, accesador;
    if (pthread_create(&creador, NULL, hilo_creador, NULL) != 0 ||
        pthread_create(&eliminador, NULL, hilo_eliminador, NULL) != 0 ||
        pthread_create(&accesador, NULL, hilo_accesador, NULL) != 0) {
        fprintf(stderr, "Error: no se pudieron crear los hilos\n");
        exit(EXIT_FAILURE);
    }

    /* El hilo principal supervisa: espera a que la simulación termine,
       revisando cada 100 ms si el usuario apretó Ctrl+C. */
    pthread_mutex_lock(&mutex);
    while (activa) {
        if (ctrl_c) {
            terminar_simulacion(FIN_USUARIO);
            break;
        }
        struct timespec limite;
        clock_gettime(CLOCK_REALTIME, &limite);
        limite = sumar_ms(limite, 100);
        pthread_cond_timedwait(&cond_fin, &mutex, &limite);
    }
    pthread_mutex_unlock(&mutex);

    pthread_join(creador, NULL);
    pthread_join(eliminador, NULL);
    pthread_join(accesador, NULL);

    /* Desde aquí ya no hay otros hilos: no hace falta el mutex */
    int t_final = segundos_transcurridos();
    printf("\n");
    disco_mostrar_mapa(&disco);
    mostrar_estadisticas(t_final);
    liberar_todo();
    return EXIT_SUCCESS;
}
