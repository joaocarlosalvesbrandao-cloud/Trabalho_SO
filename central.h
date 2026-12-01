#ifndef CENTRAL_H
#define CENTRAL_H

#include "comum.h"
#include <time.h>

#define DEF_MAXESTAFETAS 10
#define DEF_PRAZOACEITA  30
#define DEF_BINDIR       "."

/* Constantes específicas da central */
#define FICHEIRO_TMP   "/tmp/central"   /* garante instância única */
#define NOME_TARIFADOR "tarifador"
#define TAM_LINHA      256              /* tamanho máximo de um comando do administrador */
#define TAM_CAMINHO    512

#define POR_ATRIBUIR    0
#define EM_CURSO        1

typedef struct {
    int  max_estafetas;                 /* MAXESTAFETAS / -m */
    int  prazo_aceita;                  /* PRAZOACEITA  / -p (segundos) */
    char *bindir;           /* BINDIR: diretoria do tarifador */
} Config;

typedef struct {
    int    recebidos, atribuidos, concluidos, expirados, perdidos;
    double valor_concluidos;            /* valor total das entregas concluídas */
} Stats;

typedef struct 
{
    int usado;
    char username[TAM_USERNAME];
    int livre;
    int entregas;
    double ganhos;
    int id_pedido;
    int fd_cmd, fd_resp;
} Estafeta;

typedef struct 
{
    int usado;
    int id;
    char origem[TAM_NOME], destino[TAM_NOME];
    double peso, valor;
    int estado; //POR_ATRIBUIR ou EM_CURSO
    time_t fim_prazo;
    int estafeta; //índice em est[, se em curso]
} Pedido;



#endif
