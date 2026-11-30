#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
 
enum status { ST_OPEN, ST_CLOSED, ST_FILTERED, ST_ERROR };
 
static struct sockaddr_storage g_addr;
static socklen_t g_addrlen;
static int g_timeout_ms = 500;
static int g_port_start, g_port_end;
static int g_next;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static enum status g_results[65536];
 
static void set_port(struct sockaddr_storage *ss, int port)
{
    if (ss->ss_family == AF_INET)
        ((struct sockaddr_in *)ss)->sin_port = htons(port);
    else
        ((struct sockaddr_in6 *)ss)->sin6_port = htons(port);
}
 
static enum status scan_port(int port)
{
    struct sockaddr_storage ss = g_addr;
    enum status st;
    int fd;
 
    set_port(&ss, port);
    fd = socket(ss.ss_family, SOCK_STREAM, 0);
    if (fd < 0)
        return ST_ERROR;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
 
    if (connect(fd, (struct sockaddr *)&ss, g_addrlen) == 0) {
        st = ST_OPEN;
    } else if (errno == ECONNREFUSED) {
        st = ST_CLOSED;
    } else if (errno != EINPROGRESS) {
        st = ST_ERROR;
    } else {
        struct pollfd p = { .fd = fd, .events = POLLOUT };
        int n = poll(&p, 1, g_timeout_ms);
        if (n == 0) {
            st = ST_FILTERED;
        } else if (n < 0) {
            st = ST_ERROR;
        } else {
            int err = 0;
            socklen_t len = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err == 0)
                st = ST_OPEN;
            else if (err == ECONNREFUSED)
                st = ST_CLOSED;
            else
                st = ST_FILTERED;
        }
    }
    close(fd);
    return st;
}
 
static void *worker(void *arg)
{
    (void)arg;
    for (;;) {
        int port;
        pthread_mutex_lock(&g_lock);
        port = g_next++;
        pthread_mutex_unlock(&g_lock);
        if (port > g_port_end)
            break;
        g_results[port] = scan_port(port);
    }
    return NULL;
}
 
static int parse_ports(const char *s, int *a, int *b)
{
    char *end;
    long x = strtol(s, &end, 10);
    long y = x;
 
    if (end == s)
        return -1;
    if (*end == '-') {
        const char *p = end + 1;
        y = strtol(p, &end, 10);
        if (end == p)
            return -1;
    }
    if (*end != '\0' || x < 1 || y > 65535 || x > y)
        return -1;
    *a = (int)x;
    *b = (int)y;
    return 0;
}
 
static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <hote> <port | debut-fin> [timeout_ms] [threads]\n"
                    "Exemple: %s 127.0.0.1 1-1024 300 100\n", prog, prog);
}
 
int main(int argc, char **argv)
{
    struct addrinfo hints, *res;
    struct timespec t0, t1;
    int threads = 100, rc, nb_open = 0, nb_closed = 0, nb_filtered = 0, nb_err = 0;
 
    if (argc < 3 || argc > 5 || parse_ports(argv[2], &g_port_start, &g_port_end) != 0) {
        usage(argv[0]);
        return 1;
    }
    if (argc >= 4 && (g_timeout_ms = atoi(argv[3])) <= 0) {
        fprintf(stderr, "timeout invalide\n");
        return 1;
    }
    if (argc == 5 && ((threads = atoi(argv[4])) < 1 || threads > 500)) {
        fprintf(stderr, "threads invalide (1-500)\n");
        return 1;
    }
 
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(argv[1], NULL, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return 1;
    }
    memcpy(&g_addr, res->ai_addr, res->ai_addrlen);
    g_addrlen = res->ai_addrlen;
    freeaddrinfo(res);
 
    g_next = g_port_start;
    {
        int total = g_port_end - g_port_start + 1;
        pthread_t *tids;
        if (threads > total)
            threads = total;
        tids = malloc(sizeof *tids * threads);
        if (!tids)
            return 1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < threads; i++)
            pthread_create(&tids[i], NULL, worker, NULL);
        for (int i = 0; i < threads; i++)
            pthread_join(tids[i], NULL);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        free(tids);
    }
 
    printf("PORT      ETAT      SERVICE\n");
    for (int p = g_port_start; p <= g_port_end; p++) {
        switch (g_results[p]) {
        case ST_OPEN: {
            struct servent *s = getservbyport(htons(p), "tcp");
            printf("%-9d ouvert    %s\n", p, s ? s->s_name : "-");
            nb_open++;
            break;
        }
        case ST_CLOSED:   nb_closed++;   break;
        case ST_FILTERED: nb_filtered++; break;
        default:          nb_err++;      break;
        }
    }
    printf("\n%d ports scannes en %.2f s : %d ouverts, %d fermes, %d filtres, %d erreurs\n",
           g_port_end - g_port_start + 1,
           (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9,
           nb_open, nb_closed, nb_filtered, nb_err);
    return 0;
}
