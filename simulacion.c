/*
 * Simulación concurrente.
 *
 * Hilos:
 *   - creador    : crea un archivo cada 2 s (desde t = 0)
 *   - eliminador : elimina un archivo aleatorio cada 5 s (desde t = 30)
 *   - accesador  : accede a una posición lógica aleatoria cada 5 s (desde t = 30)
 *   - principal  : supervisa; espera a que la simulación termine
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

static pthread_mutex_t mutex    = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cond_fin = PTHREAD_COND_INITIALIZER;
static struct timespec t_inicio;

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
static void terminar_simulacion(void)
{
    activa = 0;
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
        fprintf(stderr, "Error: sin memoria\n");
        terminar_simulacion();
        return;
    }
    a->id = siguiente_id;
    a->tam_kb = param->min_kb + rand() % (param->max_kb - param->min_kb + 1);

    ResultadoAsignacion r = asignar_archivo(&disco, param->mecanismo, a);
    if (r != ASIG_OK) {
        printf("[t=%3ds] CREAR    archivo #%d (%d KB) necesita %d bloques -> NO SE PUDO ASIGNAR\n",
               t, a->id, a->tam_kb, a->n_datos + a->n_indices);
        free(a);
        terminar_simulacion();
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

static void mostrar_resumen(int t_final)
{
    InfoFragmentacion f = disco_fragmentacion(&disco);

    printf("\n--- Resumen (t=%d s) ---\n", t_final);
    printf("Archivos creados: %d | eliminados: %d | en disco: %d\n",
           stats.creados, stats.eliminados, n_archivos);
    printf("Bloques libres: %d / %d\n", disco.libres, disco.num_bloques);
    if (stats.accesos_realizados > 0)
        printf("Accesos: %d, promedio %.2f lecturas (min %d, max %d)\n",
               stats.accesos_realizados, (double)stats.suma_accesos / stats.accesos_realizados,
               stats.min_accesos, stats.max_accesos);
    printf("Frag. externa final %.2f%%", f.porcentaje);
    if (stats.muestras_frag > 0)
        printf(" | promedio %.2f%% | maxima %.2f%%", stats.suma_frag / stats.muestras_frag, stats.max_frag);
    printf("\n");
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
    printf("Hilos: creador (cada %d s) | eliminador y accesador (cada %d s desde t=%d s)\n\n",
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
    clock_gettime(CLOCK_REALTIME, &t_inicio);

    pthread_t creador, eliminador, accesador;
    if (pthread_create(&creador, NULL, hilo_creador, NULL) != 0 ||
        pthread_create(&eliminador, NULL, hilo_eliminador, NULL) != 0 ||
        pthread_create(&accesador, NULL, hilo_accesador, NULL) != 0) {
        fprintf(stderr, "Error: no se pudieron crear los hilos\n");
        exit(EXIT_FAILURE);
    }

    /* El hilo principal espera a que algún hilo termine la simulación */
    pthread_mutex_lock(&mutex);
    while (activa)
        pthread_cond_wait(&cond_fin, &mutex);
    pthread_mutex_unlock(&mutex);

    pthread_join(creador, NULL);
    pthread_join(eliminador, NULL);
    pthread_join(accesador, NULL);

    /* Desde aquí ya no hay otros hilos: no hace falta el mutex */
    int t_final = segundos_transcurridos();
    printf("\n");
    disco_mostrar_mapa(&disco);
    mostrar_resumen(t_final);
    liberar_todo();
    return EXIT_SUCCESS;
}
