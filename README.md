# Tarea 3 – Sistemas Operativos: Simulador de asignación de archivos

**Integrantes:** Ailyn Machuca · Benjamin Cerda
**Lenguaje:** C (C17) · **Entorno:** Linux / UNIX

Este programa simula cómo un sistema operativo administra el almacenamiento secundario con los tres
mecanismos clásicos de asignación de archivos: **contigua**, **enlazada** e **indexada**. El disco se
representa como un arreglo de bloques. Cada dos segundos se crea un archivo de tamaño aleatorio, y
desde el segundo 30 se eliminan archivos y se simulan accesos a posiciones lógicas. La simulación
termina cuando un archivo nuevo ya no cabe.

---

## 1. Compilación

```bash
make
```

Equivale a compilar con los flags exigidos:

```bash
gcc -Wall -Wextra -std=c17 main.c parametros.c disco.c asignacion.c simulacion.c -o simulador -lpthread
```

Compila sin warnings. `make clean` borra el ejecutable y el registro CSV.

> `make rapido` genera `simulador_rapido`, donde cada "segundo" dura 200 ms. Lo usamos solo para
> probar más rápido; la versión entregada (`make`) funciona en tiempo real.

---

## 2. Ejecución

Hay dos formas de entregar los parámetros.

**a) Por argumentos**

```bash
./simulador <disco_MB> <bloque_KB> <mecanismo> <min_KB> <max_KB> [semilla]
```

**b) Modo interactivo** (sin argumentos): el programa pide cada dato y, si alguno es inválido, explica
el error y lo vuelve a pedir.

```bash
./simulador
```

| Parámetro   | Descripción                                    | Restricciones                                      |
|-------------|------------------------------------------------|----------------------------------------------------|
| `disco_MB`  | Tamaño del disco en MB                         | entero entre 1 y 65536                             |
| `bloque_KB` | Tamaño de cada bloque en KB                    | entero ≥ 1; el disco debe ser múltiplo del bloque y tener al menos 2 bloques |
| `mecanismo` | `contigua`, `enlazada` o `indexada`            | también acepta `c/e/i` o `1/2/3`                   |
| `min_KB`    | Tamaño mínimo de los archivos generados        | entero ≥ 1                                         |
| `max_KB`    | Tamaño máximo de los archivos generados        | ≥ `min_KB`, ≤ tamaño del disco, y el archivo más grande debe caber en el disco vacío contando punteros e índices |
| `semilla`   | (opcional) semilla del generador aleatorio     | entero ≥ 0. Sirve para repetir corridas (los hilos pueden cambiar el orden en un mismo segundo) |

Ejemplos (disco pequeño, así se ve el mapa de bloques en pantalla):

```bash
./simulador 1 4 contigua 8 64 42
./simulador 1 4 enlazada 8 64 42
./simulador 1 4 indexada 8 64 42
./simulador 8 1 indexada 300 700 3   # archivos grandes: usan varios bloques índice
```

Con **Ctrl+C** se puede cortar la simulación en cualquier momento: el programa igual muestra las
estadísticas finales.

---

## 3. Funcionamiento

### 3.1 Línea de tiempo

| Momento                          | Evento                                                                          |
|----------------------------------|---------------------------------------------------------------------------------|
| t = 0, 2, 4, … (cada 2 s)        | **Crear** un archivo de tamaño aleatorio en `[min_KB, max_KB]`                  |
| t = 30, 35, 40, … (cada 5 s)     | **Eliminar** un archivo aleatorio (libera sus bloques)                          |
| t = 30, 35, 40, … (cada 5 s)     | **Acceder** a una posición lógica (byte) aleatoria de un archivo aleatorio      |
| Cuando un archivo no cabe        | **Fin**: se muestran el mapa del disco y las estadísticas                       |

### 3.2 Hilos y sincronización (`simulacion.c`)

Cada evento periódico lo ejecuta su propio hilo (POSIX threads):

| Hilo         | Qué hace                                                                     |
|--------------|------------------------------------------------------------------------------|
| `creador`    | crea un archivo en t = 0, 2, 4, …                                            |
| `eliminador` | elimina un archivo aleatorio en t = 30, 35, 40, …                            |
| `accesador`  | accede a una posición lógica aleatoria en t = 30, 35, 40, …                  |
| principal    | crea los hilos, espera el fin (o Ctrl+C), hace `join` y muestra las estadísticas |

- **Exclusión mutua:** el disco, la tabla de archivos, las estadísticas y el CSV son compartidos, así que
  se protegen con **un solo mutex**. Cada evento completo (por ejemplo, buscar bloques y ocuparlos) se
  ejecuta con el mutex tomado, así dos hilos nunca modifican el disco al mismo tiempo. Los `printf` también
  van dentro del mutex, para que las líneas de distintos hilos no se mezclen.
- **Espera periódica:** cada hilo duerme con `pthread_cond_timedwait` hasta su próximo segundo,
  medido desde el inicio de la simulación (así no se acumula desfase). Mientras espera, el mutex queda libre
  para los otros hilos.
- **Término:** cuando un archivo no cabe, el hilo creador pone `activa = 0` y hace
  `pthread_cond_broadcast`. Así los hilos dormidos despiertan de inmediato, ven que terminó y salen. No
  hace falta esperar a que se cumpla su próximo turno.
- Si en un mismo segundo coinciden eventos (por ejemplo, en t = 30), el orden en que se ejecutan
  depende del planificador del SO. Esto es esperable en un programa concurrente, y el mutex garantiza que
  el resultado siempre sea consistente.

### 3.3 Representación del disco (`disco.c`)

El disco es un arreglo de `N = disco / bloque` bloques. Para cada bloque se guarda:

| Arreglo         | Contenido                                                                 |
|-----------------|---------------------------------------------------------------------------|
| `dueno[b]`      | id del archivo que usa el bloque, o `LIBRE` (-1)                          |
| `tipo[b]`       | `'D'` bloque de datos, `'I'` bloque índice, `'.'` libre                   |
| `siguiente[b]`  | puntero escrito dentro del bloque (enlazada / cadena de índices), o -1    |
| `libres`        | contador de bloques libres                                                |

Además, el "directorio" (`Archivo` en `asignacion.h`) guarda por cada archivo su tamaño, su bloque de
inicio y la lista de bloques que usa, así siempre se sabe qué bloques tiene cada archivo y dónde están.

En discos de hasta 1024 bloques se dibuja un **mapa** (cada 5 s y al final): `.` libre, una letra por
archivo (id módulo 62) y `#` para los bloques índice.

### 3.4 Mecanismos de asignación (`asignacion.c`)

Se usa un puntero de **4 bytes** (número de bloque de 32 bits). Con `B` = tamaño de bloque en bytes:

| Mecanismo  | Cómo asigna                                                                                   | Bloques que usa un archivo de `T` bytes                     | Cómo encuentra el bloque lógico `k`                                   | Lecturas de disco |
|------------|-----------------------------------------------------------------------------------------------|-------------------------------------------------------------|-----------------------------------------------------------------------|-------------------|
| Contigua   | *First-fit*: primer tramo de bloques libres seguidos que alcance                              | `⌈T / B⌉`                                                   | cálculo directo: `inicio + k`                                         | **1**             |
| Enlazada   | Cualquier bloque libre; cada bloque guarda 4 B con el puntero al siguiente                    | `⌈T / (B − 4)⌉`                                             | se recorre la cadena desde el primer bloque siguiendo `siguiente[]`   | **k + 1**         |
| Indexada   | Cualquier bloque libre + bloques índice. Cada índice tiene `B/4` punteros: `B/4 − 1` a datos y el último al siguiente índice | `⌈T / B⌉` datos + `⌈datos / (B/4 − 1)⌉` índices | se leen índices hasta el `j = k / (B/4 − 1)`, y luego el dato | **j + 2**         |

- En enlazada e indexada los bloques libres se toman recorriendo el disco en forma circular desde una
  posición aleatoria, para que no queden necesariamente juntos (como en un disco real).
- En indexada, si el archivo cabe en un solo bloque índice (lo normal), el acceso cuesta 2 lecturas.
  Para archivos más grandes se usa el **esquema enlazado de bloques índice** (Silberschatz): el último
  puntero de cada índice apunta al siguiente.
- El acceso se resuelve **solo con lo que el mecanismo permite saber**: en enlazada se siguen los
  punteros del disco, no la lista del directorio. Por eso el número de lecturas es realista.

Ejemplo de salida de un acceso en enlazada:

```
[t= 35s] ACCESO   archivo #8 (53 KB) -> posicion logica 43239 (byte)
         recorrido: 172 -> 173 -> 174 -> 175 -> 176 -> 177 -> 178 -> 179 -> 180 -> ... (1 bloques mas) -> 182
         bloque logico 10 -> bloque fisico 182 | accesos a disco: 11
```

### 3.5 Fragmentación externa

Se calcula recorriendo el disco y midiendo los **huecos** (tramos de bloques libres seguidos):

```
fragmentación externa (%) = (1 − mayor_hueco / bloques_libres) × 100
```

- 0 %: todo el espacio libre está junto en un solo hueco.
- Cerca de 100 %: el espacio libre está repartido en muchos huecos chicos.

Se registra **después de cada creación y eliminación**: se muestra en pantalla, se acumula para el
promedio y el máximo, y se escribe en `registro_fragmentacion.csv`
(`segundo, evento, archivos, bloques_libres, huecos, mayor_hueco, frag_externa_pct`), que se puede
abrir en Excel para graficar.

En **contigua** la fragmentación externa es lo que termina la simulación: puede haber espacio libre
suficiente en total, pero ningún hueco del tamaño necesario. En **enlazada** e **indexada** se mide igual,
pero no impide asignar, porque los bloques no necesitan estar seguidos.

### 3.6 Término y estadísticas finales

La simulación termina cuando un archivo nuevo no se puede asignar. Se distinguen dos motivos:

1. **Espacio insuficiente**: los bloques libres no alcanzan (contando punteros e índices).
2. **Fragmentación externa** (solo contigua): hay bloques libres suficientes, pero ningún hueco alcanza.

Al final se muestra:

| Grupo                     | Datos                                                                                  |
|---------------------------|----------------------------------------------------------------------------------------|
| Motivo de término         | archivo que no cupo, bloques que necesitaba, libres y mayor hueco                      |
| Archivos                  | creados, eliminados y vigentes                                                         |
| Utilización del disco     | bloques ocupados (datos / índice) y libres, datos reales, espacio usado en punteros/índices, fragmentación interna |
| Fragmentación externa     | final, promedio y máxima, número de huecos                                             |
| Accesos                   | cantidad de accesos simulados y lecturas de disco por acceso (promedio, mínimo, máximo) |

---

## 4. Decisiones de diseño

1. **Un hilo por evento periódico, con un solo mutex.** Así queda reflejado que la creación, la eliminación
   y el acceso ocurren en paralelo. Usamos un único mutex (en vez de uno por estructura) porque cada evento
   toca a la vez el disco, la tabla de archivos y las estadísticas, y con varios mutex habría riesgo de
   *deadlock*. Como cada evento dura muy poco, no se pierde concurrencia útil. El programa se probó con
   ThreadSanitizer (`-fsanitize=thread`) y no reporta *data races*.
2. **Puntero de 4 bytes**, el tamaño típico de un número de bloque de 32 bits. En enlazada le quita 4 B a
   cada bloque. En indexada define cuántas entradas tiene un bloque índice (`B/4`).
3. **Overhead incluido al asignar**: un archivo solo se crea si caben sus datos **y** sus punteros o
   bloques índice.
4. **First-fit en contigua**: es la estrategia más simple y la más usada en los apuntes. Deja ver
   claramente cómo se forman los huecos.
5. **Posición lógica en bytes**: se elige un byte al azar dentro del archivo y se convierte a bloque lógico
   (`byte / bytes_útiles_por_bloque`). Así se nota que en enlazada caben menos datos por bloque.
6. **Validación estricta de la entrada**: se rechaza todo lo que no sea un entero completo (`"12abc"`,
   negativos, etc.) y se verifica la coherencia entre los parámetros antes de partir.
7. **Ctrl+C controlado** (`SIGINT`): el manejador solo levanta una bandera, porque dentro de un manejador
   de señales no es seguro usar mutex ni `printf`. El hilo principal revisa esa bandera cada 100 ms y, si
   está activa, termina la simulación igual que en el caso normal (`broadcast`, `join` y estadísticas).
8. **Memoria**: todo lo pedido con `malloc` se libera al terminar.
9. **Semilla opcional**: los tamaños de archivo y las elecciones al azar salen de `rand()`. Si se entrega una semilla, la secuencia de números se repite y se puede reproducir una corrida (por ejemplo, para mostrar en el video un caso donde la contigua termina por fragmentación externa). Si no se entrega, se usa la hora actual y cada corrida es distinta; igual la semilla usada se muestra en el encabezado, para poder repetirla. Como los hilos pueden cambiar el orden de los eventos de un mismo segundo, la repetición es muy parecida pero no idéntica.

---

## 5. Estructura del proyecto

| Archivo         | Contenido                                                                        |
|-----------------|----------------------------------------------------------------------------------|
| `main.c`          | punto de entrada: lee parámetros y lanza la simulación                         |
| `parametros.c/.h` | ingreso por argumentos o interactivo, y validación                            |
| `disco.c/.h`      | representación del disco, ocupar/liberar bloques, fragmentación externa, mapa |
| `asignacion.c/.h` | los tres mecanismos: asignar, liberar, acceder a una posición lógica          |
| `simulacion.c/.h` | hilos, mutex/variable de condición, eventos, registro CSV y estadísticas      |
| `Makefile`      | `make`, `make rapido`, `make clean`                                              |
