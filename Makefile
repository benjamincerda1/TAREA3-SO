CC        = gcc
CFLAGS    = -Wall -Wextra -std=c17
LDFLAGS   = -lpthread
FUENTES   = main.c parametros.c disco.c asignacion.c simulacion.c
CABECERAS = parametros.h disco.h asignacion.h simulacion.h
PROGRAMA  = simulador

all: $(PROGRAMA)

$(PROGRAMA): $(FUENTES) $(CABECERAS)
	$(CC) $(CFLAGS) $(FUENTES) -o $(PROGRAMA) $(LDFLAGS)

# Version acelerada solo para probar: cada "segundo" dura 200 ms
rapido: $(FUENTES) $(CABECERAS)
	$(CC) $(CFLAGS) -DTICK_MS=200 $(FUENTES) -o $(PROGRAMA)_rapido $(LDFLAGS)

clean:
	rm -f $(PROGRAMA) $(PROGRAMA)_rapido registro_fragmentacion.csv

.PHONY: all rapido clean
