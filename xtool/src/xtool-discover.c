// xtool-discover: descubre máquinas xTool en la LAN igual que xTool Studio.
// Envía {"ip","port","requestId"} a 224.0.1.77:20000 y escucha respuestas unicast.
// Uso: xtool-discover [segundos=6]
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MCAST_ADDR "224.0.1.77"
#define MCAST_PORT 20000

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 6;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    struct sockaddr_in local = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(fd, (struct sockaddr *)&local, sizeof local) < 0) { perror("bind"); return 1; }
    socklen_t ll = sizeof local;
    getsockname(fd, (struct sockaddr *)&local, &ll);
    int lport = ntohs(local.sin_port);

    unsigned char ttl = 4, loop = 0;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);

    // Enviamos una vez por cada interfaz IPv4 activa (no loopback), con su IP en el mensaje.
    struct ifaddrs *ifs, *ifa;
    if (getifaddrs(&ifs) < 0) { perror("getifaddrs"); return 1; }

    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(MCAST_PORT)};
    inet_pton(AF_INET, MCAST_ADDR, &dst.sin_addr);

    long long end = now_ms() + secs * 1000LL, next_send = 0;
    int round = 0;
    struct pollfd p = {.fd = fd, .events = POLLIN};

    while (now_ms() < end) {
        if (now_ms() >= next_send && round < 3) {
            for (ifa = ifs; ifa; ifa = ifa->ifa_next) {
                if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
                if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) continue;
                if (!(ifa->ifa_flags & IFF_MULTICAST)) continue;
                struct in_addr ia = ((struct sockaddr_in *)ifa->ifa_addr)->sin_addr;
                setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ia, sizeof ia);
                char ip[INET_ADDRSTRLEN], msg[160];
                inet_ntop(AF_INET, &ia, ip, sizeof ip);
                int n = snprintf(msg, sizeof msg, "{\"ip\":\"%s\",\"port\":%d,\"requestId\":%lld}",
                                 ip, lport, now_ms());
                if (sendto(fd, msg, n, 0, (struct sockaddr *)&dst, sizeof dst) < 0)
                    fprintf(stderr, "[%s] sendto: %s\n", ifa->ifa_name, strerror(errno));
                else
                    fprintf(stderr, "[%s] -> %s\n", ifa->ifa_name, msg);
            }
            round++;
            next_send = now_ms() + 3000;
        }
        if (poll(&p, 1, 200) > 0) {
            char buf[4096];
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            ssize_t r = recvfrom(fd, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
            if (r <= 0) continue;
            buf[r] = 0;
            char fip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &from.sin_addr, fip, sizeof fip);
            printf("%s:%d  %s\n", fip, ntohs(from.sin_port), buf);
            fflush(stdout);
        }
    }
    freeifaddrs(ifs);
    close(fd);
    return 0;
}
