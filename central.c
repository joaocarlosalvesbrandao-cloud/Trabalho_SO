#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/wait.h>
#include <signal.h>  
#include <errno.h>

#include "central.h"


volatile sig_atomic_t terminar = 0;

void trata_sinal(int sig){ 
        terminar = 1;
}

int main(int argc, char *argv[]) { // Vai receber estes dois argumentos para o "-m" ou "-p"

        char msg[TAM_LINHA];
        char buf[TAM_LINHA];
        Config cfg;

        Stats estatisticas = {0,0,0,0,0,0.0}; // Inicializar a estrutura tudo a 0

        setbuf(stdout, NULL);

        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler=trata_sinal;
        sa.sa_flags=0;
        sigaction(SIGINT, &sa, NULL);
        sigaction(SIGTERM, &sa, NULL); //para kill pid

        signal(SIGPIPE, SIG_IGN); //ignorar sinais do pipe

        char *central_pipe = getenv("CENTRAL_PIPE");
        if(central_pipe==NULL){
                printf("Erro: a variável de ambiente CENTRAL_PIPE não está definida \n");
                exit(1);
        }

        int f = open(FICHEIRO_TMP, O_CREAT | O_EXCL | O_RDWR, 0666);
        if(f == -1){
                if (errno == EEXIST)
                        printf("A central já está em execução\n");
                else
                        perror("Erro na criação do ficheiro temporário");
                exit(1);
        }
        close(f);

        char *s;

        s = getenv("MAXESTAFETAS");
        cfg.max_estafetas = s ? atoi(s) : DEF_MAXESTAFETAS;

        s = getenv("PRAZOACEITA");
        cfg.prazo_aceita = s ? atoi(s) : DEF_PRAZOACEITA;

        s = getenv("BINDIR");
        cfg.bindir = s ? s : DEF_BINDIR;



        int opt;
        while ((opt = getopt(argc, argv, "m:p:")) != -1) { // getopt vai ler o que foi inserido no comando, neste caso ao iniciar o program "./central -p .... -m ....""
                                                           // ele vai ler e ver se existe essas letras (m, p), os ":" a separar é para ler logo o que está a seguir dessa letra
                                                           // guardando isso na variavel optarg (variável default e automática da biblioteca "unistd.h")
                                                           // A função getopt retorna a propria letra que leu se correr bem, quando acaba de ter tudo, devolve -1
                if (opt == 'm'){
                        cfg.max_estafetas = atoi(optarg); // Converte o valor que leu em string e guarda na respetiva variavel
                }

                if (opt == 'p') {
                        cfg.prazo_aceita = atoi(optarg);

                }
        }


        int pipe_c2t[2]; // Criar array para guardar a entrada/saida do tunel, [0] saída, [1] entrada
        int pipe_t2c[2]; // ------- Igual ao de cima -------

        if (pipe(pipe_c2t) == -1) { // pipe(.....), cria o pipe (central -> tarifador)
                perror("Erro ao criar o pipe para o tarifador");
                unlink(FICHEIRO_TMP);
                exit(1);
        }
        if (pipe(pipe_t2c)== -1) { // pipe(....), cria o pipe (tarifador -> central)
                perror("Erro ao criar o pipe de rececao do tarifador");
                close(pipe_c2t[0]);
                close(pipe_c2t[1]);
                unlink(FICHEIRO_TMP);
                exit(1);
        }

        int retproc = 0;
        pid_t pid = fork();
        if(pid == -1){
                perror("erro no fork");
                close(pipe_c2t[0]);
                close(pipe_c2t[1]);

                close(pipe_t2c[0]);
                close(pipe_t2c[1]);
                unlink(FICHEIRO_TMP);
                exit(1);
        }

        char caminho_tarifador[TAM_CAMINHO];
        snprintf(caminho_tarifador, sizeof(caminho_tarifador), "%s/%s", cfg.bindir, NOME_TARIFADOR);
        if(pid ==0){
                //filho
                signal(SIGINT, SIG_IGN); //Ignorar o ctr c no tarifador

                signal(SIGPIPE, SIG_DFL);

                //substituição Stdin
                close(0);
                dup(pipe_c2t[0]);
                close(pipe_c2t[0]);
                close(pipe_c2t[1]);

                //substituição Stdout
                close(1);
                dup(pipe_t2c[1]);
                close(pipe_t2c[0]);
                close(pipe_t2c[1]);

                execl(caminho_tarifador, "tarifador", NULL);
                perror("erro no exec do tarifador");
                exit(1);
        }
        //Fechar os pipes criados para o filho
        close(pipe_c2t[0]); //fechar porque o pai não vai ler
        close(pipe_t2c[1]); //Fechar porque o pai não vai escrever

        //Num pipe
        /*
                [0] é a ponta de leitura
                [1] é a ponta de escrita
                //mas como criamos os 
        */

        while (!terminar)
        {
        
                printf("Comando > " );
                if(fgets(msg, sizeof(msg), stdin)==NULL)//EOF
                        break;

                char comando[50];
                
                //Le a partir de um array, lê msg -> comando
                if (sscanf(msg, "%49s", comando) !=1) // Lẽ a primeira palavra para identificar qual o comando
                        continue;

                if(strcasecmp(comando, "encerra")==0) {
                        printf("A encerrar a central\n");
                        break;
                }
                else if (strcasecmp(comando, "stats")==0) {
                        printf("Estatísticas:\n");
                        printf("Encomendas recebidas: %d\n", estatisticas.recebidos);
                        printf("Encomendas atribuídas: %d\n", estatisticas.atribuidos);
                        printf("Encomendas concluídas: %d\n", estatisticas.concluidos);
                        printf("Encomendas expiradas: %d\n", estatisticas.expirados);
                        printf("Encomendas perdidas: %d\n", estatisticas.perdidos);
                        printf("Valor total das encomendas: %.2f\n", estatisticas.valor_concluidos);
                }


                // Comandos ainda não existentes 
                else if (strcasecmp(comando, "estafetas") == 0 ||
                                strcasecmp(comando, "pedidos") == 0){
                                printf("O comando '%s' ainda não existe\n", comando);
                }
                else if(strcasecmp(comando, "prazo")==0){
                        int n;
                        if(sscanf(msg, "%*s %d", &n) != 1 || n<=0)
                                printf("Uso correto: prazo (n>0)\n");
                        else{
                                cfg.prazo_aceita = n;
                                printf("Prazo de aceitação: %d segundos\n", n);
                        }
                }

                else if (strcasecmp(comando, "pedido") == 0){
                        char origem[TAM_NOME+1];
                        char destino[TAM_NOME+1];
                        double peso;

                        // Se conseguir ler os 3 elementos corretamente, o formato está correto
                        if (sscanf(msg, "%*s %16s %16s %lf", origem, destino, &peso) != 3 || peso <= 0) {
                                printf("Erro: formato inválido!\n");
                                printf("Uso correto: pedido <origem> <destino> <peso> (ex: pedido Lisboa Porto 15.5)\n");
                                continue;
                        }
                        if (strlen(origem) > 15 || strlen(destino) > 15) {
                                printf("Insira uma origem/destino com até 15 caracteres\n");
                                continue;
                        }

                        estatisticas.recebidos++; // Incrementa o numero do pedido

                        char msg_tarifador[TAM_LINHA];
                        // Isto serve para criar uma string nova com o que o sscanf leu, ou seja, apenas a origem, destino e peso
                        snprintf(msg_tarifador, sizeof(msg_tarifador), "%s %s %.2f\n", origem, destino, peso); // FUnciona como o printf, só que guarda o valor numa variavel

                        if(write(pipe_c2t[1], msg_tarifador, strlen(msg_tarifador))==-1){
                                perror("errro na escrita para o stdin tarifador");
                                break;
                        }

                        int n = read(pipe_t2c[0], buf, sizeof(buf)-1); //sizeof(buf)-1 para ter espaço para o \0

                        if(n == -1){
                                perror("errro na leitura stdout tarifador");
                                break;
                        }
                        if(n == 0){
                                printf("O tarifador terminou\n");
                                break;
                        }
                        buf[n]='\0';
                        printf("Recebi: %s\n", buf);

                }

                else {
                        printf("\nComando desconhecido\n");
                }
        }
        if(terminar)
                printf("\nSinal recebido: a encerrar a central\n");

        close(pipe_c2t[1]);
        kill(pid, SIGTERM);

        while (waitpid(pid, &retproc, 0) == -1 && errno == EINTR)
                ;
        
        if (WIFEXITED(retproc))
                printf("Tarifador terminou com o código %d\n", WEXITSTATUS(retproc));
        else if (WIFSIGNALED(retproc))
                printf("Tarifador terminado pelo sinal %d\n", WTERMSIG(retproc));

        close(pipe_t2c[0]);
        
        
        unlink(FICHEIRO_TMP);

        return 0;
}
