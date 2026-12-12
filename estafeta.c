#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/select.h>

#include "estafeta.h"

int main(int argc, char *argv[]) {
        char meu_pipe[TAM_PIPE];
        char linha[TAM_LINHA];     // passo 9
        char comando[50];          // passo 9
        MsgTexto resp;
        int n;

        setbuf(stdout, NULL);   // o "Comando > " aparece logo, sem esperar pelo \n

        // 1. validar o argumento
        if (argc != 2) {
                printf("Uso: %s <username>\n", argv[0]);
                exit(1);
        }
        if (strlen(argv[1]) >= TAM_USERNAME) {
                printf("O username pode ter no máximo %d caracteres\n", TAM_USERNAME - 1);
                exit(1);
        }

        // 2. SIGPIPE ignorado
        signal(SIGPIPE, SIG_IGN);

        // 3. a central está a correr?
        char *central_pipe = getenv("CENTRAL_PIPE");
        if (central_pipe == NULL) {
                printf("Erro: a variável de ambiente CENTRAL_PIPE não está definida\n");
                exit(1);
        }

        // 4. criar o seu pipe
        snprintf(meu_pipe, sizeof(meu_pipe), FORMATO_PIPE, getpid());
        if (mkfifo(meu_pipe, 0666) == -1) {
                perror("Erro ao criar o pipe do estafeta");
                exit(1);
        }

        // 5. abrir o pipe da central. Com O_NONBLOCK o open não fica à espera: falha logo se o
        //    pipe não existir (central terminou) ou se ninguém o estiver a ler (central morta, pipe velho)
        int fd_central = open(central_pipe, O_WRONLY | O_NONBLOCK);
        if (fd_central == -1) {
                printf("A central não está em execução\n");
                unlink(meu_pipe);
                exit(1);
        }

        // 6. enviar o registo
        MsgRegistoEst  registo;
        memset(&registo, 0, sizeof( registo));
        strcpy( registo.tipo, TIPO_REGISTO);
        strcpy( registo.username, argv[1]);
        strcpy( registo.pipe, meu_pipe);
        if (write(fd_central, &registo, sizeof( registo)) == -1) {
                printf("A central não está em execução\n");
                close(fd_central);
                unlink(meu_pipe);
                exit(1);
        }

        // 7. abrir o seu pipe (bloqueia até a central o abrir para escrita)
        int fd_meu = open(meu_pipe, O_RDONLY);
        if (fd_meu == -1) {
                perror("Erro ao abrir o pipe do estafeta");
                close(fd_central);
                unlink(meu_pipe);
                exit(1);
        }

        // 8. resposta ao registo
        n = read(fd_meu, &resp, sizeof(resp));
        if (n <= 0 || strcmp(resp.tipo, TIPO_RECUSADO) == 0) {
                if (n <= 0)
                        printf("A central terminou\n");
                else
                        printf("Registo recusado: %s\n", resp.texto);
                close(fd_meu);
                close(fd_central);
                unlink(meu_pipe);
                exit(1);
        }
        printf("%s\n", resp.texto);

        //select
        int mostra_prompt = 1;
        while (1)
        {
            if (mostra_prompt)
                printf("Comando > ");
            mostra_prompt = 1;
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(0, &fds); //TECLADO
            FD_SET(fd_meu, &fds); //pipe da central

            if(select(fd_meu +1, &fds, NULL, NULL, NULL) == -1){
                perror("Erro no select");
                break;                
            }
            if(FD_ISSET(fd_meu, &fds)){
                // mensagem da central
                n = read(fd_meu, &resp, sizeof(resp));
                        if (n == 0) {
                                printf("\nA central terminou\n");
                                break;
                        }
                        if (n == -1) {
                                perror("Erro na leitura do pipe");
                                break;
                        }
                        if (strcmp(resp.tipo, TIPO_PING) == 0) {
                                mostra_prompt = 0;   // ping da central: não imprime nada nem repete o prompt
                                continue;
                        }
                        printf("\n%s\n", resp.texto);
                        if (strcmp(resp.tipo, TIPO_ENCERRA) == 0)
                                break;
            }
            if (FD_ISSET(0, &fds)) {
                n = read(0, linha, sizeof(linha) - 1);
                if (n <= 0)
                    strcpy(linha, "sai");     // EOF: sai do sistema
                else
                    linha[n] = '\0';

                if (sscanf(linha, "%49s", comando) != 1)
                        continue;                 // linha vazia

                MsgComando cmd;
                memset(&cmd, 0, sizeof(cmd));
                char extra[2];   // se houver mais texto a seguir aos parâmetros, o comando é inválido

                if (strcmp(comando, TIPO_ACEITA) == 0) {
                        if (sscanf(linha, "%*s %d %1s", &cmd.id, extra) != 1) {
                            printf("Uso correto: aceita <id>\n");
                            continue;
                        }

                }
                else if (strcmp(comando, TIPO_ENTREGUE) != 0 && strcmp(comando, TIPO_ESTADO) != 0 &&
                        strcmp(comando, TIPO_GANHOS) != 0 && strcmp(comando, TIPO_SAI) != 0) {
                        printf("Comando desconhecido\n");
                        continue;
                }
                else if (sscanf(linha, "%*s %1s", extra) == 1) {   // entregue, estado, ganhos e sai não têm parâmetros
                        printf("Erro: o comando %s não tem parâmetros\n", comando);
                        continue;
                }

                strcpy(cmd.tipo, comando);    // só chega aqui se for um dos 5 comandos
                strcpy(cmd.pipe, meu_pipe);

                if (write(fd_central, &cmd, sizeof(cmd)) == -1) {
                        printf("A central terminou\n");
                        break;
                }
                if (strcmp(cmd.tipo, TIPO_SAI) == 0) {
                        printf("Saiu do sistema\n");
                        break;
                }
        }
        }

        
        // fim (passo 10)
        close(fd_central);
        close(fd_meu);
        unlink(meu_pipe);
        return 0;
}