#include "central.h"

#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/wait.h>
#include <signal.h>  
#include <errno.h>
#include <sys/stat.h>
#include <pthread.h>

volatile sig_atomic_t terminar = 0;


void trata_sinal(int sig){ 
        terminar = 1;
}
int tarifa(TDADOS *pdados, char *origem, char *destino, double peso, char *reposta, int tam){
        char msg_tarifador[TAM_LINHA];
        snprintf(msg_tarifador, sizeof(msg_tarifador),"%s %s %.2f\n", origem, destino, peso);

        pthread_mutex_lock(pdados->mutex);

        if(write(pdados->pipe_c2t[1], msg_tarifador, strlen(msg_tarifador))==-1){
                pthread_mutex_unlock(pdados->mutex);
                perror("Erro na escrita para o tarifador");
                return -1; 
        }

        int n = read(pdados->pipe_t2c[0], reposta, tam-1);

        pthread_mutex_unlock(pdados->mutex);

        if(n==-1){
                perror("Erro na leitura do tarifador");
                return -1;
        }
        if(n==0){
                printf("O tarifador terminou \n");
                return -1;
        }
        reposta[n]='\0';
        return 0;
};

void envia_estafeta(TDADOS *pdados, int i, char *tipo, char *texto){
        MsgTexto m; 
        memset(&m, 0, sizeof(m));
        strcpy(m.tipo, tipo);
        snprintf(m.texto, sizeof(m.texto), "%s", texto);
        if(write(pdados->est[i].fd, &m, sizeof(m))==-1){
                printf("\nEstafeta %s desapareceu\n", pdados->est[i].username);
                close(pdados->est[i].fd);
                unlink(pdados->est[i].pipe);
                pdados->est[i].usado =0;
        }
};

void anuncia_pedido(TDADOS *pdados, int idx_est, int idx_ped, time_t agora) {
        int restante = (int)(pdados->ped[idx_ped].fim_prazo - agora);
        char texto[TAM_TEXTO];
        if (restante < 0) {
                restante = 0;
        }

        snprintf(texto, sizeof(texto), "[ANUNCIO] Pedido %d: %s -> %s (%.2f kg, %.2f EUR) | Restam %ds",
         pdados->ped[idx_ped].id,
         pdados->ped[idx_ped].origem,
         pdados->ped[idx_ped].destino,
         pdados->ped[idx_ped].peso,
         pdados->ped[idx_ped].valor,
         restante);

        envia_estafeta(pdados, idx_est, TIPO_ANUNCIO, texto);
}

void trata_pedido(TDADOS *pdados, MsgPedido *pedido){
        int id;
        char origem[TAM_NOME+1];
        char destino[TAM_NOME+1];
        double peso;
        char reposta[TAM_LINHA];

        pedido->corpo[TAM_CORPO-1]= '\0';

        if(sscanf(pedido->corpo, "%d %16s %16s %lf", &id, origem, destino, &peso) !=4){
                printf("\n Pedido com formato inválido: %s\n", pedido->corpo);
                return;
        }
        if(tarifa(pdados, origem, destino, peso,reposta, sizeof(reposta))==-1)
                return;

        double dist, valor;

        if (sscanf(reposta, "%lf %lf", &dist, &valor) != 2) {
                printf("\nErro ao ler resposta do tarifador: %s\n", reposta);
                return;
        }
        
        pthread_mutex_lock(pdados->mutex);
        pdados->estatisticas.recebidos++;

        int pos = -1;
        int por_atribuir = 0;

        for (int i = 0; i < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; i++) { // Vai procurar uma vaga livre no array 
                if (pdados->ped[i].usado == 1 && pdados->ped[i].estado == POR_ATRIBUIR) {
                        por_atribuir++;
                }
                else if (pdados->ped[i].usado == 0 && pos == -1) {
                        pos = i;
                }
        }

        if (por_atribuir >= LIMITE_PEDIDOS || pos == -1) {
                printf("Pedido %d foi descartado por já existirem 30 pedidos por atribuir", id);
                pthread_mutex_unlock(pdados->mutex);
                return;
        }

        if (pos != -1) { // Se o valor for != -1, significa que encontrou uma posição livre
                pdados->ped[pos].usado = 1;
                pdados->ped[pos].id = id;
                pdados->ped[pos].peso = peso;
                pdados->ped[pos].valor = valor;
                strcpy(pdados->ped[pos].origem, origem);
                strcpy(pdados->ped[pos].destino, destino);
                pdados->ped[pos].estado = POR_ATRIBUIR;
                pdados->ped[pos].fim_prazo = time(NULL) + pdados->cfg.prazo_aceita;
                pdados->ped[pos].tempo_restante = pdados->cfg.prazo_aceita;
                pdados->ped[pos].estafeta = -1;        
        }

        for (int i = 0; i < LIMITE_ESTAFETAS; i++) {
                if (pdados->est[i].usado == 1 && pdados->est[i].livre == 1) {
                        anuncia_pedido(pdados, i, pos, time(NULL));
                        printf("\nPedido %d anunciado a %s\n", pdados->ped[pos].id, pdados->est[i].username);
                }
        }

        pthread_cond_signal(pdados->cond);
        pthread_mutex_unlock(pdados->mutex);
        printf("\n Pedido %d recebido e tarifado: %s -> %s, %.2f kg -> %s", id, origem, destino, peso, reposta);
};

void trata_comando(TDADOS *pdados, MsgComando *c) {
        pthread_mutex_lock(pdados->mutex);

        int i = -1;
        for (int k = 0; k < LIMITE_ESTAFETAS; k++)
                if (pdados->est[k].usado && strcmp(pdados->est[k].pipe, c->pipe) == 0)
                        i = k;

        if (i == -1) {
                printf("\nComando '%s' de um estafeta desconhecido\n", c->tipo);
        }
        else {
                pdados->est[i].ultima_atividade = time(NULL);

                if (strcmp(c->tipo, TIPO_ACEITA) == 0) {
                        if (pdados->est[i].livre == 0) {// Verifica se o estafeta está livre
                                envia_estafeta(pdados, i, TIPO_TEXTO, "Erro: já tens uma entrega em curso");
                        }
                        else {
                                int p = -1;
                                for (int k = 0; k < (LIMITE_ESTAFETAS + LIMITE_PEDIDOS); k++) {
                                        if (pdados->ped[k].usado == 1 && pdados->ped[k].id == c->id) {
                                                p = k;
                                                break;
                                        }
                                }

                                if (p == -1) {
                                        envia_estafeta(pdados, i, TIPO_TEXTO, "Erro: o pedido não existe.");
                                }

                                else if (pdados->ped[p].estado == EM_CURSO) {
                                        envia_estafeta(pdados, i, TIPO_TEXTO, "Erro: o pedido já foi atribuido a outro estafeta.");
                                }

                                else if (time(NULL) >= pdados->ped[p].fim_prazo) {
                                        pdados->ped[p].usado = 0;
                                        pdados->estatisticas.expirados++;
                                        envia_estafeta(pdados, i, TIPO_TEXTO, "Erro: o pedido já expirou.");
                                }

                                else {
                                        pdados->ped[p].estado = EM_CURSO;
                                        pdados->ped[p].estafeta = i;
                                        pdados->ped[p].tempo_restante = (int)(pdados->ped[p].fim_prazo - time(NULL));

                                        pdados->est[i].livre = 0;
                                        pdados->est[i].id_pedido = c->id;
                                        pdados->estatisticas.atribuidos++;
                                        printf("Pedido %d atribuído a %s\n", c->id, pdados->est[i].username);

                                        char texto[TAM_TEXTO];
                                        snprintf(texto, sizeof(texto), "Pedido %d atribuido! %s -> %s (%.2f EUR)",
                                                pdados->ped[p].id,
                                                pdados->ped[p].origem,
                                                pdados->ped[p].destino,
                                                pdados->ped[p].valor);

                                        envia_estafeta(pdados, i, TIPO_TEXTO, texto);
                                }
                        }
                }

                else if (strcmp(c->tipo, TIPO_ENTREGUE) == 0) {
                        if (pdados->est[i].livre == 1) {
                                envia_estafeta(pdados, i, TIPO_TEXTO, "Erro: não tens nenhuma entrega em curso.");
                        }
                        else {
                                for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                                        if (pdados->ped[k].usado == 1 && pdados->ped[k].id == pdados->est[i].id_pedido) {
                                                double val = pdados->ped[k].valor;

                                                pdados->est[i].entregas++;
                                                pdados->est[i].ganhos += val;

                                                pdados->estatisticas.concluidos++;
                                                pdados->estatisticas.valor_concluidos += val;
                                                printf("Pedido %d concluido por %s", pdados->ped[k].id, pdados->est[i].username);

                                                pdados->ped[k].usado = 0;
                                                char texto[TAM_TEXTO];
                                                snprintf(texto, sizeof(texto), "Entrega %d concluida! Valor: %.2f EUR", pdados->ped[k].id, val);
                                                envia_estafeta(pdados, i, TIPO_TEXTO, texto);
                                                break;
                                        }
                                }
                                pdados->est[i].livre = 1;
                                pdados->est[i].id_pedido = -1;
                        }
                }

                else if (strcmp(c->tipo, TIPO_ESTADO) == 0) {
                        if(pdados->est[i].livre == 1) {
                                envia_estafeta(pdados, i, TIPO_TEXTO, "Estado: Livre");
                        }
                        else {
                                for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                                        if (pdados->ped[k].usado == 1 && pdados->ped[k].id == pdados->est[i].id_pedido) {
                                                char texto[TAM_TEXTO];
                                                snprintf(texto, sizeof(texto), "ID: %d\nOrigem: %s\nDestino: %s\nPeso: %.2f\nValor: %.2f\n",
                                                        pdados->ped[k].id, pdados->ped[k].origem, pdados->ped[k].destino, pdados->ped[k].peso, pdados->ped[k].valor);
                                                envia_estafeta(pdados, i, TIPO_TEXTO, texto);
                                                break;
                                        }
                                }
                        }
                }

                else if (strcmp(c->tipo, TIPO_GANHOS) == 0) {
                        char texto[TAM_TEXTO];
                        snprintf(texto, sizeof(texto), "Entregas concluidas: %d | Total ganho: %.2f EUR",
                                        pdados->est[i].entregas,
                                        pdados->est[i].ganhos);
                        envia_estafeta(pdados, i, TIPO_TEXTO, texto);
                }

                else if (strcmp(c->tipo, TIPO_SAI) == 0) {
                        printf("\nEstafeta %s saiu\n", pdados->est[i].username);
                        close(pdados->est[i].fd);
                        unlink(pdados->est[i].pipe); // apaga o named pipe do estafete quando ele sai
                        pdados->est[i].usado = 0;

                        if (pdados->est[i].livre == 0) { // Verifica se o estafeta estava ocupado
                                for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                                        if (pdados->ped[k].usado == 1 && pdados->ped[k].id == pdados->est[i].id_pedido) {
                                                pdados->ped[k].usado = 0;
                                                pdados->estatisticas.perdidos++;
                                                printf("\nPedido %d perdido (estafeta %s saiu)\n", pdados->ped[k].id, pdados->est[i].username);
                                                break;
                                        }
                                }
                        }
                }

                else {
                        char texto[TAM_TEXTO];
                        snprintf(texto, sizeof(texto), "O comando '%s' ainda não existe", c->tipo);
                        envia_estafeta(pdados, i, TIPO_TEXTO, texto);
                }
        }

        pthread_mutex_unlock(pdados->mutex);
}

void regista_estafeta(TDADOS *pdados, MsgRegistoEst *registo){
        int fd = open(registo->pipe, O_WRONLY);
        if(fd==-1){
                perror("Erro ao abrir o pipe do estafeta");
                return;               
        }

        pthread_mutex_lock(pdados->mutex);

        int ligados=0, pos=-1, repetido =0;
        for(int i = 0; i<LIMITE_ESTAFETAS; i++){
                if(pdados->est[i].usado){
                        ligados++;
                        if(strcmp(pdados->est[i].username, registo->username)==0)
                                repetido = 1;
  
                }
                else if(pos==-1)
                        pos=i; //primeira posição
        }
        
        if(repetido || ligados >= pdados->cfg.max_estafetas || pos==-1){
                //estafeta recusado
                MsgTexto resp;
                memset(&resp, 0,sizeof(resp));
                strcpy(resp.tipo, TIPO_RECUSADO);
                if(repetido)
                      strcpy(resp.texto, "Já existe um estafeta com esse nome");
                else
                        strcpy(resp.texto, "Foi atingido o número máximo de estafetas");
                write(fd, &resp, sizeof(resp));
                close(fd);
                printf("\nRegisto de %s recusado: %s\n", registo->username, resp.texto);

        }
        else{
                //estafeta aceite
                Estafeta *e = &pdados->est[pos];     // atalho para não repetir pdados->est[pos]
                e->usado = 1;
                strcpy(e->username, registo->username);
                strcpy(e->pipe, registo->pipe);
                e->fd = fd;
                e->livre = 1;
                e->entregas = 0;
                e->ganhos = 0;
                e->id_pedido = -1;
                e->ultima_atividade = time(NULL);
                printf("\nEstafeta %s entrou\n", registo->username);
                envia_estafeta(pdados, pos, TIPO_TEXTO, "Registo aceite. Bem-vindo!");
                time_t agora = time(NULL);

                for (int k = 0; k < (LIMITE_PEDIDOS + LIMITE_ESTAFETAS); k++) {
                        if (pdados->est[pos].usado == 1 && pdados->ped[k].usado == 1 && pdados->ped[k].estado == POR_ATRIBUIR && pdados->ped[k].fim_prazo > agora) {
                                anuncia_pedido(pdados, pos, k, agora);
                        }
                }
        }

        pthread_mutex_unlock(pdados->mutex);                
};


void *le_central_pipe(void *dados){
        //ciclo de read do central_pipe
        TDADOS *pdados= (TDADOS *)dados;

        char tipo[TAM_TIPO];
        do
        {
                if (read(pdados->fd_central, tipo, TAM_TIPO) != TAM_TIPO) {
                        printf("\nErro na leitura do CENTRAL_PIPE\n");
                        break;
                }
                tipo[TAM_TIPO-1] = '\0'; //garante o \0 antes do strcmp

                if(strcmp(tipo, TIPO_ENCERRA) == 0){//escrito pela central
                        pdados->trinco = 1;
                } 

                else if(strcmp(tipo, TIPO_PEDIDO)==0){
                        MsgPedido pedido;
                        strcpy(pedido.tipo, tipo);
                        read(pdados->fd_central, (char*)&pedido + TAM_TIPO, sizeof(pedido) -TAM_TIPO);
                        trata_pedido(pdados, &pedido);
                }
                else if(strcmp(tipo, TIPO_REGISTO)==0){
                        MsgRegistoEst registo;
                        strcpy(registo.tipo, tipo);
                        read(pdados->fd_central, (char*)&registo + TAM_TIPO, sizeof(registo) -TAM_TIPO);
                        regista_estafeta(pdados,&registo);
                }
                else if(strcmp(tipo, TIPO_ACEITA)==0 || strcmp(tipo, TIPO_ENTREGUE)==0 || strcmp(tipo, TIPO_ESTADO)==0 || strcmp(tipo, TIPO_GANHOS)==0 || strcmp(tipo, TIPO_SAI)==0){
                        MsgComando comando;
                        strcpy(comando.tipo, tipo);
                        read(pdados->fd_central, (char*)&comando + TAM_TIPO, sizeof(comando) -TAM_TIPO);
                        trata_comando(pdados,&comando);
                }
                else
                        printf("\n Mensagem de tipo desconhecido: %s\n", tipo);
                
        }
        while(pdados->trinco == 0);
        pthread_exit(NULL);
}

void *monitoriza_estafetas(void *dados) {
        TDADOS *pdados = (TDADOS *)dados;

        while (pdados->trinco == 0) {
                sleep(2);
                pthread_mutex_lock(pdados->mutex);
                time_t agora = time(NULL);

                for (int i = 0; i < LIMITE_ESTAFETAS; i++) {
                        if (pdados->est[i].usado == 1 && (agora - pdados->est[i].ultima_atividade) >= 10) {
                                printf("\nEstafeta %s desapareceu (timeout 10s)\n", pdados->est[i].username);

                                if (pdados->est[i].livre == 0) {
                                        for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                                                if (pdados->ped[k].usado == 1 && pdados->ped[k].id == pdados->est[i].id_pedido) {
                                                        pdados->ped[k].usado = 0;
                                                        pdados->estatisticas.perdidos++;
                                                        printf("Pedido %d dado como perdido\n", pdados->ped[k].id);
                                                        break;
                                                }
                                        }
                                }

                                close(pdados->est[i].fd);
                                unlink(pdados->est[i].pipe);
                                pdados->est[i].usado = 0;
                        }
                }
                pthread_mutex_unlock(pdados->mutex);
        }
        pthread_exit(NULL);
}

void *gere_prazos(void *dados) {
        TDADOS *pdados = (TDADOS *)dados;

        pthread_mutex_lock(pdados->mutex);
        while (pdados->trinco == 0) {
                time_t agora = time(NULL);
                time_t menor_prazo = 0;

                for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                        if (pdados->ped[k].usado == 1 && pdados->ped[k].estado == POR_ATRIBUIR) {
                                if (agora >= pdados->ped[k].fim_prazo) {
                                        pdados->ped[k].usado = 0;
                                        pdados->estatisticas.expirados++;
                                        printf("\nPedido %d expirou (nao foi aceite a tempo)\n", pdados->ped[k].id);
                                }
                                else if (menor_prazo == 0 || pdados->ped[k].fim_prazo < menor_prazo) {
                                        menor_prazo = pdados->ped[k].fim_prazo;
                                }
                        }
                }

                if (pdados->trinco != 0)
                        break;

                if (menor_prazo == 0) {
                        pthread_cond_wait(pdados->cond, pdados->mutex);
                }
                else {
                        struct timespec ts;
                        ts.tv_sec = menor_prazo;
                        ts.tv_nsec = 0;
                        pthread_cond_timedwait(pdados->cond, pdados->mutex, &ts);
                }
        }
        pthread_mutex_unlock(pdados->mutex);
        pthread_exit(NULL);
}

int main(int argc, char *argv[]) { // Vai receber estes dois argumentos para o "-m" ou "-p"

        char msg[TAM_LINHA];
        char buf[TAM_LINHA];

        TDADOS dados;
        memset(&dados, 0, sizeof(dados)); //iniciar tudo a 0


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
        dados.cfg.max_estafetas = s ? atoi(s) : DEF_MAXESTAFETAS;

        s = getenv("PRAZOACEITA");
        dados.cfg.prazo_aceita = s ? atoi(s) : DEF_PRAZOACEITA;

        s = getenv("BINDIR");
        dados.cfg.bindir = s ? s : DEF_BINDIR;



        int opt;
        while ((opt = getopt(argc, argv, "m:p:")) != -1) { // getopt vai ler o que foi inserido no comando, neste caso ao iniciar o program "./central -p .... -m ....""
                                                           // ele vai ler e ver se existe essas letras (m, p), os ":" a separar é para ler logo o que está a seguir dessa letra
                                                           // guardando isso na variavel optarg (variável default e automática da biblioteca "unistd.h")
                                                           // A função getopt retorna a propria letra que leu se correr bem, quando acaba de ter tudo, devolve -1
                if (opt == 'm'){
                        dados.cfg.max_estafetas = atoi(optarg); // Converte o valor que leu em string e guarda na respetiva variavel
                }

                if (opt == 'p') {
                        dados.cfg.prazo_aceita = atoi(optarg);

                }
        }

        //Namedpipe da central
        if(mkfifo(central_pipe, 0666)==-1 && errno != EEXIST){
                perror("Erro a criar named pipe da central");
                unlink(FICHEIRO_TMP);
                exit(1);
        }
        dados.fd_central = open(central_pipe, O_RDWR); //não bloqueante
        if(dados.fd_central==-1){
                perror("Erro abrir o named pipe da central");
                unlink(central_pipe);
                unlink(FICHEIRO_TMP);
                exit(1);
        }


        if (pipe(dados.pipe_c2t) == -1) { // pipe(.....), cria o pipe (central -> tarifador)
                perror("Erro ao criar o pipe para o tarifador");
                close(dados.fd_central);
                unlink(central_pipe);
                unlink(FICHEIRO_TMP);
                exit(1);
        }
        if (pipe(dados.pipe_t2c)== -1) { // pipe(....), cria o pipe (tarifador -> central)
                perror("Erro ao criar o pipe de rececao do tarifador");
                close(dados.pipe_c2t[0]);
                close(dados.pipe_c2t[1]);
                close(dados.fd_central);
                unlink(central_pipe);
                unlink(FICHEIRO_TMP);
                exit(1);
        }

        int retproc = 0;
        pid_t pid = fork();
        if(pid == -1){
                perror("erro no fork");
                close(dados.pipe_c2t[0]);
                close(dados.pipe_c2t[1]);

                close(dados.pipe_t2c[0]);
                close(dados.pipe_t2c[1]);

                close(dados.fd_central);
                unlink(central_pipe);
                unlink(FICHEIRO_TMP);
                exit(1);
        }

        char caminho_tarifador[TAM_CAMINHO];
        snprintf(caminho_tarifador, sizeof(caminho_tarifador), "%s/%s", dados.cfg.bindir, NOME_TARIFADOR);
        if(pid ==0){
                //filho
                signal(SIGINT, SIG_IGN); //Ignorar o ctr c no tarifador

                signal(SIGPIPE, SIG_DFL);
                close(dados.fd_central);

                //substituição Stdin
                close(0);
                dup(dados.pipe_c2t[0]);
                close(dados.pipe_c2t[0]);
                close(dados.pipe_c2t[1]);
                

                //substituição Stdout
                close(1);
                dup(dados.pipe_t2c[1]);
                close(dados.pipe_t2c[0]);
                close(dados.pipe_t2c[1]);

          
                execl(caminho_tarifador, "tarifador", NULL);
                perror("erro no exec do tarifador");
                exit(1);
        }
        //Fechar os pipes criados para o filho
        close(dados.pipe_c2t[0]); //fechar porque o pai não vai ler
        close(dados.pipe_t2c[1]); //Fechar porque o pai não vai escrever

        //Num pipe
        /*
                [0] é a ponta de leitura
                [1] é a ponta de escrita
                //mas como criamos os 
        */
        //bloquear os sinais SIGINT e SIGTERM para a thread que irá receber as mensagens do namepipeCentral 
        sigset_t sinais;
        sigemptyset(&sinais);
        sigaddset(&sinais, SIGINT);
        sigaddset(&sinais, SIGTERM);
        pthread_sigmask(SIG_BLOCK, &sinais, NULL); //herdar o bloqueio de sinais
        pthread_mutex_t mutex;
        pthread_mutex_init(&mutex, NULL);
        dados.mutex = &mutex;
        pthread_cond_t cond;
        pthread_cond_init(&cond, NULL);
        dados.cond = &cond;
        
        pthread_t thread_pipe;
        pthread_t thread_mon;
        pthread_t thread_prazos;

        int thread_ok = (pthread_create(&thread_pipe, NULL, le_central_pipe, &dados) == 0);
        int mon_ok = (pthread_create(&thread_mon, NULL, monitoriza_estafetas, &dados) == 0);
        int prazos_ok = (pthread_create(&thread_prazos, NULL, gere_prazos, &dados) == 0);

        pthread_sigmask(SIG_UNBLOCK, &sinais, NULL); //a thread principal volta a receber sinais
        if(!thread_ok || !mon_ok || !prazos_ok){
                printf("Erro ao criar as threads da central\n");
                terminar = 1;
        }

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
                        pthread_mutex_lock(dados.mutex);
                        printf("Estatísticas:\n");
                        printf("Encomendas recebidas: %d\n", dados.estatisticas.recebidos);
                        printf("Encomendas atribuídas: %d\n", dados.estatisticas.atribuidos);
                        printf("Encomendas concluídas: %d\n", dados.estatisticas.concluidos);
                        printf("Encomendas expiradas: %d\n", dados.estatisticas.expirados);
                        printf("Encomendas perdidas: %d\n", dados.estatisticas.perdidos);
                        printf("Valor total das encomendas: %.2f\n", dados.estatisticas.valor_concluidos);
                        pthread_mutex_unlock(dados.mutex);
                }

                else if (strcasecmp(comando, "estafetas") == 0) {
                   pthread_mutex_lock(dados.mutex);
                   int cont = 0;
                   for (int i = 0; i < LIMITE_ESTAFETAS; i++) {
                           if (dados.est[i].usado == 1) {
                                   cont++;
                                   if (dados.est[i].livre == 1)
                                           printf("- %s | Livre | Entregas: %d | Ganhos: %.2f EUR\n",
                                                  dados.est[i].username, dados.est[i].entregas, dados.est[i].ganhos);
                                   else
                                           printf("- %s | Ocupado (Pedido %d) | Entregas: %d | Ganhos: %.2f EUR\n",
                                                  dados.est[i].username, dados.est[i].id_pedido, dados.est[i].entregas, dados.est[i].ganhos);
                           }
                   }
                   if (cont == 0)
                           printf("Nao existem estafetas ligados.\n");
                   pthread_mutex_unlock(dados.mutex);
                }

                else if (strcasecmp(comando, "pedidos") == 0) {
                        pthread_mutex_lock(dados.mutex);
                        int cont = 0;
                        time_t agora = time(NULL);
                        for (int k = 0; k < LIMITE_ESTAFETAS + LIMITE_PEDIDOS; k++) {
                                if (dados.ped[k].usado == 1) {
                                        cont++;
                                        if (dados.ped[k].estado == POR_ATRIBUIR) {
                                                int restante = (int)(dados.ped[k].fim_prazo - agora);
                                                if (restante < 0) restante = 0;
                                                printf("- Pedido %d: %s -> %s (%.2f kg, %.2f EUR) | Por atribuir | Restam %ds\n",
                                                       dados.ped[k].id, dados.ped[k].origem, dados.ped[k].destino,
                                                       dados.ped[k].peso, dados.ped[k].valor, restante);
                                        }
                                        else {
                                                printf("- Pedido %d: %s -> %s (%.2f kg, %.2f EUR) | Em curso (Estafeta: %s)\n",
                                                       dados.ped[k].id, dados.ped[k].origem, dados.ped[k].destino,
                                                       dados.ped[k].peso, dados.ped[k].valor,
                                                       dados.est[dados.ped[k].estafeta].username);
                                        }
                                }
                        }
                        if (cont == 0)
                                printf("Nao existem pedidos ativos.\n");
                        pthread_mutex_unlock(dados.mutex);
                }

               else if(strcasecmp(comando, "prazo")==0){
                        int n;
                        if(sscanf(msg, "%*s %d", &n) != 1 || n<=0)
                                printf("Uso correto: prazo (n>0)\n");
                        else{
                                pthread_mutex_lock(dados.mutex);
                                dados.cfg.prazo_aceita = n;
                                pthread_mutex_unlock(dados.mutex);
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
                        

                        if(tarifa(&dados, origem, destino, peso, buf, sizeof(buf))==-1)
                                break;
                        pthread_mutex_lock(dados.mutex);
                        dados.estatisticas.recebidos++; // Incrementa o numero do pedido
                        pthread_mutex_unlock(dados.mutex);
                        printf("Recebi: %s\n", buf);

                }

                else {
                        printf("\nComando desconhecido\n");
                }
        }
        if(terminar)
                printf("\nSinal recebido: a encerrar a central\n");

        if (thread_ok) {
           char tipo[TAM_TIPO];
           memset(tipo, 0, sizeof(tipo));
           strcpy(tipo, TIPO_ENCERRA);
           write(dados.fd_central, tipo, TAM_TIPO);
           pthread_join(thread_pipe, NULL);
        }

        pthread_mutex_lock(dados.mutex);
        dados.trinco = 1;
        pthread_cond_broadcast(dados.cond);
        pthread_mutex_unlock(dados.mutex);

        if (mon_ok) {
                pthread_join(thread_mon, NULL);
        }
        if (prazos_ok) {
                pthread_join(thread_prazos, NULL);
        }

        // 2. avisar os estafetas
        pthread_mutex_lock(dados.mutex);
        for (int i = 0; i < LIMITE_ESTAFETAS; i++) {
                if (dados.est[i].usado) {
                        envia_estafeta(&dados, i, TIPO_ENCERRA, "A central foi encerrada");
                        if (dados.est[i].usado) {    // o envia_estafeta pode tê-lo removido
                                close(dados.est[i].fd);
                                dados.est[i].usado = 0;
                        }
                }
        }

        pthread_mutex_unlock(dados.mutex);

        close(dados.pipe_c2t[1]);
        kill(pid, SIGTERM);

        while (waitpid(pid, &retproc, 0) == -1 && errno == EINTR)
                ;
        
        if (WIFEXITED(retproc)) // Para a parte de detetar os estafetas desaparecidos teriamos que ter um thread a mais na central responável por receber todos os sinais dos outros programas que depois reencaminha para para a thread que escreve no pipe dos tarifadores.
                printf("Tarifador terminou com o código %d\n", WEXITSTATUS(retproc));

        else if (WIFSIGNALED(retproc))
                printf("Tarifador terminado pelo sinal %d\n", WTERMSIG(retproc));

        close(dados.pipe_t2c[0]);
        close(dados.fd_central);
        unlink(central_pipe);
        unlink(FICHEIRO_TMP);

        pthread_mutex_destroy(&mutex);
        pthread_cond_destroy(&cond);
        return 0;
}