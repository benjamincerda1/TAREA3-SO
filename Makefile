CC        = gcc
CFLAGS    = -Wall -Wextra -std=c17
LDFLAGS   = -lpthread
FUENTES   = main.c parametros.c disco.c asignacion.c
CABECERAS = parametros.h disco.h asignacion.h
PROGRAMA  = simulador

all: $(PROGRAMA)

$(PROGRAMA): $(FUENTES) $(CABECERAS)
	$(CC) $(CFLAGS) $(FUENTES) -o $(PROGRAMA) $(LDFLAGS)

clean:
	rm -f $(PROGRAMA)

.PHONY: all clean
