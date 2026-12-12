#ifndef CENTRAL_H
#define CENTRAL_H

#include "comum.h"
#include <time.h>
#include <pthread.h>

#define DEF_MAXESTAFETAS 10
#define DEF_PRAZOACEITA  30
#define DEF_BINDIR       "."

/* Constantes específicas da central */
#define FICHEIRO_TMP   "/tmp/central"   /* garante instância única */
#define NOME_TARIFADOR "tarifador"
#define TAM_LINHA      256              /* tamanho máximo de um comando do administrador */
#define TAM_CAMINHO    512
#define PERIODO_PING   3                /* segundos entre pings aos estafetas (deteção em menos de 10 s) */

#define POR_ATRIBUIR    0
#define EM_CURSO        1

typedef struct {
    int  max_estafetas;                 /* MAXESTAFETAS / -m */
    int  prazo_aceita;                  /* PRAZOACEITA  / -p (segundos) */
    char *bindir;                       /* BINDIR: diretoria do tarifador */
} Config;

typedef struct {
    int    recebidos, atribuidos, concluidos, expirados, perdidos;
    double valor_concluidos;            /* valor total das entregas concluídas */
} Stats;

typedef struct {
    int usado;
    char username[TAM_USERNAME];
    int livre;
    int entregas;
    double ganhos;
    int id_pedido;
    char pipe[TAM_PIPE]; //NOME DO PIPE DO ESTAFETA
    int fd; //PIPE ABERTO PARA ESCRITA
} Estafeta;

typedef struct {
    int usado;
    int id;
    char origem[TAM_NOME], destino[TAM_NOME];
    double peso, valor;
    int estado;                         /* POR_ATRIBUIR ou EM_CURSO */
    time_t fim_prazo;
    int tempo_restante;                 /* guarda os segundos que faltavam quando foi aceite */
    int estafeta;                       /* índice em est[], se em curso */
} Pedido;

typedef struct {
    Config cfg;
    Stats estatisticas;
    Estafeta est[LIMITE_ESTAFETAS];
    Pedido ped[LIMITE_PEDIDOS + LIMITE_ESTAFETAS]; // Array para guardar todos os pedidos ativos (30 + 20)
    int pipe_c2t[2];                //central -> tarifador
    int pipe_t2c[2];                //traifador-> central
    int fd_central; //0_RDWR
    int trinco; //0 continua e 1 termina
    pthread_mutex_t *mutex; 

    pthread_cond_t *cond;
} TDADOS;

#endif