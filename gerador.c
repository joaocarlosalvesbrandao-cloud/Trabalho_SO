#include "comum.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>

volatile sig_atomic_t terminar = 0;

void trata_sinal(int sig) {
    (void)sig;
    terminar = 1;
}

int main(int argc, char *argv[]) {
    // 1. Validar argumento obrigatório <o-meu-id>
    if (argc != 2) {
        printf("Uso: %s <o-meu-id>\n", argv[0]);
        exit(1);
    }

    int meu_id = atoi(argv[1]);
    if (meu_id <= 0) {
        printf("Erro: <o-meu-id> deve ser um inteiro positivo\n");
        exit(1);
    }

    // 2. Ler variáveis de ambiente
    char *central_pipe = getenv("CENTRAL_PIPE");
    if (central_pipe == NULL) { // verifica se a variavel de ambiente existe
        printf("Erro: a variável de ambiente CENTRAL_PIPE não está definida\n");
        exit(1);
    }

    char *s = getenv("INTMIN");
    int intmin;
    if (s != NULL) {
        intmin = atoi(s);     // Se a variável de ambiente INTMIN existir, converte-a para inteiro
    } 
    
    else {
        intmin = DEF_INTMIN;  // Se não existir (s == NULL), usa o valor por omissão (2)
    }

    s = getenv("INTMAX");
    int intmax;

    if (s != NULL) {
        intmax = atoi(s);
    }

    else {
        intmax = DEF_INTMIN;
    }

    if (intmin <= 0 || intmax < intmin) {
        printf("Erro: intervalos inválidos (INTMIN > 0 e INTMAX >= INTMIN)\n");
        exit(1);
    }

    // 3. Verificar se a central está em execução e abrir o pipe
    if (access(central_pipe, F_OK) != 0) {  // F_OK flag para verificar se o  ficheiro do named pipe existe
        printf("Erro: a central não está em execução\n");
        exit(1);
    }

    int fd_central = open(central_pipe, O_WRONLY);
    if (fd_central == -1) {
        perror("Erro ao abrir o pipe da central");
        exit(1);
    }

    // 4. Libertar a consola (correr em background automaticamente)
    pid_t pid = fork();
    if (pid == -1) {
        perror("Erro no fork");
        close(fd_central);
        exit(1);
    }
    if (pid > 0) {
        // Processo pai termina imediatamente e devolve a consola
        close(fd_central);
        exit(0);
    }

    // --- A partir daqui corre apenas o filho em background ---

    // 5. Configurar sinais (SIGTERM termina; SIGPIPE ignorado para detetar fecho da central)
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = trata_sinal;
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    srand(time(NULL) + getpid() + meu_id); // evita sementes iguais se lançar 2 geradores no mesmo segundo

    const char *locais[] = {
        "isec", "estadio", "baixa", "hospital", "estacao",
        "solum", "celas", "portagem", "universidade", "shopping"
    };

    int num_locais = 10;
    int n = 1;

    while (!terminar) {
        int id_pedido = meu_id * 1000 + n;
        n++;

        int idx_origem = rand() % num_locais;
        int idx_destino = rand() % num_locais;
        while (idx_destino == idx_origem) {
            idx_destino = rand() % num_locais;
        }

        double peso = 0.5 + (rand() % 246) / 10.0; // Peso entre 0.5 e 25.0 kg

        MsgPedido m;
        memset(&m, 0, sizeof(m));
        strcpy(m.tipo, TIPO_PEDIDO);
        snprintf(m.corpo, sizeof(m.corpo), "%d %s %s %.2f",
                 id_pedido, locais[idx_origem], locais[idx_destino], peso);

        // Se a central terminar, o write falha (SIGPIPE/EPIPE) e o gerador termina
        if (write(fd_central, &m, sizeof(m)) == -1) {
            break;
        }

        int espera = intmin + rand() % (intmax - intmin + 1);
        sleep(espera);
    }

    close(fd_central);
    return 0;
}