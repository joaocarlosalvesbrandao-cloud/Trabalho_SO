all: central estafeta gerador

central: central.c central.h comum.h
	gcc central.c -o central -pthread

estafeta: estafeta.c estafeta.h comum.h
	gcc estafeta.c -o estafeta

gerador: gerador.c comum.h
	gcc gerador.c -o gerador

clean:
	rm -f central estafeta gerador

