#define _GNU_SOURCE
#include "web-discover.h"

#include <arpa/inet.h>
#include <cjson/cJSON.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// Mismo protocolo que xtool-discover y xTool Studio: JSON al grupo 224.0.1.77:20000 y respuestas unicast.
#define MCAST_ADDR "224.0.1.77"
#define MCAST_PORT 20000
enum { SEARCH_MS = 5000, RESEND_MS = 2000, ROUNDS = 3, M2_PORT = 28900, SWEEP_MS = 1200, SWEEP_BATCH = 128 };

struct WebDiscover {
    pthread_t thread;
    pthread_mutex_t mutex;
    bool started, quit;
    WebDiscoverStatus status;
};

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool web_discover_valid_host(const char *host) {
    struct in_addr address;
    if (!host || strlen(host) > 15 || inet_pton(AF_INET, host, &address) != 1) return false;
    uint32_t ip = ntohl(address.s_addr);
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
}

static void copy_text(char *out, size_t size, const cJSON *item) {
    if (!cJSON_IsString(item)) return;
    size_t at = 0;
    for (const unsigned char *c = (const unsigned char *)item->valuestring; *c && at + 1 < size; ++c)
        out[at++] = *c < 32 || *c == 127 ? ' ' : (char)*c;   // sin controles: el texto llega de la red
    out[at] = 0;
}

static void remember(WebDiscover *discover, const char *ip, const char *payload) {
    cJSON *object = cJSON_Parse(payload);
    if (!cJSON_IsObject(object)) { cJSON_Delete(object); return; }
    WebDevice device = {0};
    snprintf(device.ip, sizeof device.ip, "%s", ip);
    copy_text(device.name, sizeof device.name, cJSON_GetObjectItemCaseSensitive(object, "deviceName"));
    const cJSON *sn = cJSON_GetObjectItemCaseSensitive(object, "deviceSn");
    if (!sn) sn = cJSON_GetObjectItemCaseSensitive(object, "deviceSN");
    copy_text(device.sn, sizeof device.sn, sn);
    copy_text(device.code, sizeof device.code, cJSON_GetObjectItemCaseSensitive(object, "deviceCode"));
    copy_text(device.firmware, sizeof device.firmware, cJSON_GetObjectItemCaseSensitive(object, "firmwareVersion"));
    device.m2 = !strcmp(device.code, "JS002");
    cJSON_Delete(object);
    if (!web_discover_valid_host(ip)) return;
    pthread_mutex_lock(&discover->mutex);
    WebDiscoverStatus *status = &discover->status;
    int at = 0;
    while (at < status->count && strcmp(status->devices[at].ip, ip)) ++at;
    if (at < WEB_DISCOVER_MAX) {
        status->devices[at] = device;
        if (at == status->count) ++status->count;
    }
    pthread_mutex_unlock(&discover->mutex);
}

static bool quitting(WebDiscover *discover) {
    pthread_mutex_lock(&discover->mutex);
    bool quit = discover->quit;
    pthread_mutex_unlock(&discover->mutex);
    return quit;
}

static void send_round(int fd, struct ifaddrs *interfaces, int port) {
    struct sockaddr_in destination = {.sin_family = AF_INET, .sin_port = htons(MCAST_PORT)};
    inet_pton(AF_INET, MCAST_ADDR, &destination.sin_addr);
    for (struct ifaddrs *item = interfaces; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET) continue;
        if (!(item->ifa_flags & IFF_UP) || (item->ifa_flags & IFF_LOOPBACK) || !(item->ifa_flags & IFF_MULTICAST)) continue;
        struct in_addr local = ((struct sockaddr_in *)item->ifa_addr)->sin_addr;
        char ip[INET_ADDRSTRLEN], text[128];
        inet_ntop(AF_INET, &local, ip, sizeof ip);
        if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &local, sizeof local) < 0) continue;
        int length = snprintf(text, sizeof text, "{\"ip\":\"%s\",\"port\":%d,\"requestId\":%lld}",
                              ip, port, (long long)time(NULL) * 1000);
        sendto(fd, text, (size_t)length, 0, (struct sockaddr *)&destination, sizeof destination);
    }
}

static void add_scanned(WebDiscover *discover, const char *ip) {
    pthread_mutex_lock(&discover->mutex);
    WebDiscoverStatus *status = &discover->status;
    bool known = false;
    for (int i = 0; i < status->count; ++i) known |= !strcmp(status->devices[i].ip, ip);
    if (!known && status->count < WEB_DISCOVER_MAX) {
        WebDevice *device = &status->devices[status->count++];
        memset(device, 0, sizeof *device);
        snprintf(device->ip, sizeof device->ip, "%s", ip);
        device->scanned = true;
    }
    pthread_mutex_unlock(&discover->mutex);
}

// Respaldo cuando la máquina no contesta al multicast (la M2 por WiFi no lo hace): prueba el puerto de la
// M2 en cada equipo de la subred. Solo abre conexiones TCP y las cierra; el modelo se comprueba al conectar.
static void sweep(WebDiscover *discover, struct ifaddrs *interfaces) {
    for (struct ifaddrs *item = interfaces; item && !quitting(discover); item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET || !item->ifa_netmask) continue;
        if (!(item->ifa_flags & IFF_UP) || (item->ifa_flags & IFF_LOOPBACK)) continue;
        uint32_t own = ntohl(((struct sockaddr_in *)item->ifa_addr)->sin_addr.s_addr);
        uint32_t mask = ntohl(((struct sockaddr_in *)item->ifa_netmask)->sin_addr.s_addr);
        char own_text[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &(struct in_addr){htonl(own)}, own_text, sizeof own_text);
        if (!web_discover_valid_host(own_text)) continue;
        if ((mask & 0xFFFFFF00u) != 0xFFFFFF00u) mask = 0xFFFFFF00u;   // como mucho 254 equipos por interfaz
        uint32_t first = (own & mask) + 1, last = (own | ~mask) - 1;
        for (uint32_t start = first; start <= last && !quitting(discover); start += SWEEP_BATCH) {
            struct pollfd polls[SWEEP_BATCH];
            uint32_t hosts[SWEEP_BATCH];
            int count = 0;
            for (uint32_t host = start; host <= last && count < SWEEP_BATCH; ++host) {
                if (host == own) continue;
                int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
                if (fd < 0) continue;
                struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(M2_PORT), .sin_addr.s_addr = htonl(host)};
                if (connect(fd, (struct sockaddr *)&address, sizeof address) < 0 && errno != EINPROGRESS) { close(fd); continue; }
                polls[count] = (struct pollfd){.fd = fd, .events = POLLOUT};
                hosts[count++] = host;
            }
            long long end = now_ms() + SWEEP_MS;
            while (now_ms() < end && !quitting(discover)) {
                if (poll(polls, (nfds_t)count, 100) < 0) break;
                int pending = 0;
                for (int i = 0; i < count; ++i) {
                    if (polls[i].fd < 0) continue;
                    if (polls[i].revents) {
                        int error = 0;
                        socklen_t length = sizeof error;
                        if (getsockopt(polls[i].fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && !error) {
                            char ip[INET_ADDRSTRLEN];
                            inet_ntop(AF_INET, &(struct in_addr){htonl(hosts[i])}, ip, sizeof ip);
                            add_scanned(discover, ip);
                        }
                        close(polls[i].fd);
                        polls[i].fd = -1;
                    } else ++pending;
                }
                if (!pending) break;
            }
            for (int i = 0; i < count; ++i) if (polls[i].fd >= 0) close(polls[i].fd);
            if (start + SWEEP_BATCH < start) break;
        }
    }
}

static void *search(void *user) {
    WebDiscover *discover = user;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct ifaddrs *interfaces = NULL;
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY)};
    socklen_t length = sizeof local;
    if (fd >= 0 && bind(fd, (struct sockaddr *)&local, sizeof local) == 0 &&
        getsockname(fd, (struct sockaddr *)&local, &length) == 0 && getifaddrs(&interfaces) == 0) {
        unsigned char ttl = 4, loop = 0;
        setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
        setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop);
        long long start = now_ms(), next = start;
        int sent = 0;
        struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
        while (now_ms() - start < SEARCH_MS && !quitting(discover)) {
            if (sent < ROUNDS && now_ms() >= next) {
                send_round(fd, interfaces, ntohs(local.sin_port));
                ++sent;
                next += RESEND_MS;
            }
            if (poll(&poll_fd, 1, 200) > 0) {
                char buffer[2048];
                struct sockaddr_in from;
                socklen_t from_length = sizeof from;
                ssize_t size = recvfrom(fd, buffer, sizeof buffer - 1, 0, (struct sockaddr *)&from, &from_length);
                if (size <= 0) continue;
                buffer[size] = 0;
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
                remember(discover, ip, buffer);
            }
        }
        sweep(discover, interfaces);
    }
    if (interfaces) freeifaddrs(interfaces);
    if (fd >= 0) close(fd);
    pthread_mutex_lock(&discover->mutex);
    discover->status.running = false;
    pthread_mutex_unlock(&discover->mutex);
    return NULL;
}

WebDiscover *web_discover_new(void) {
    WebDiscover *discover = calloc(1, sizeof *discover);
    if (!discover) return NULL;
    if (pthread_mutex_init(&discover->mutex, NULL)) { free(discover); return NULL; }
    return discover;
}

void web_discover_free(WebDiscover *discover) {
    if (!discover) return;
    pthread_mutex_lock(&discover->mutex);
    discover->quit = true;
    pthread_mutex_unlock(&discover->mutex);
    if (discover->started) pthread_join(discover->thread, NULL);
    pthread_mutex_destroy(&discover->mutex);
    free(discover);
}

bool web_discover_start(WebDiscover *discover) {
    pthread_mutex_lock(&discover->mutex);
    bool busy = discover->status.running;
    pthread_mutex_unlock(&discover->mutex);
    if (busy) return false;
    if (discover->started) pthread_join(discover->thread, NULL);   // la anterior ya terminó
    discover->started = false;
    pthread_mutex_lock(&discover->mutex);
    discover->status.count = 0;
    discover->status.running = true;
    ++discover->status.round;
    pthread_mutex_unlock(&discover->mutex);
    if (pthread_create(&discover->thread, NULL, search, discover)) {
        pthread_mutex_lock(&discover->mutex);
        discover->status.running = false;
        pthread_mutex_unlock(&discover->mutex);
        return false;
    }
    discover->started = true;
    return true;
}

WebDiscoverStatus web_discover_status(WebDiscover *discover) {
    pthread_mutex_lock(&discover->mutex);
    WebDiscoverStatus view = discover->status;
    pthread_mutex_unlock(&discover->mutex);
    return view;
}
