// algoc.exe: cliente HTTP mínimo por named pipe de Windows para el algo-server (SOLO referencia de desarrollo bajo Wine).
// Uso: algoc.exe <pipe> <token> <ruta> <fichero-json-del-cuerpo|->   (POST)
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "uso: algoc <pipe> <token> <ruta> <json|->\n"); return 2; }
    char pipe[512];
    snprintf(pipe, sizeof pipe, "\\\\.\\pipe\\%s", argv[1]);

    char *body = NULL; long blen = 0;
    if (strcmp(argv[4], "-") != 0) {
        FILE *f = fopen(argv[4], "rb");
        if (!f) { perror("json"); return 2; }
        fseek(f, 0, SEEK_END); blen = ftell(f); fseek(f, 0, SEEK_SET);
        body = malloc(blen + 1);
        if (fread(body, 1, blen, f) != (size_t)blen) { perror("lectura"); return 2; }
        fclose(f);
    }

    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 50; i++) {
        h = CreateFileA(pipe, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeA(pipe, 1000); else Sleep(200);
    }
    if (h == INVALID_HANDLE_VALUE) { fprintf(stderr, "no se pudo abrir %s (err %lu)\n", pipe, GetLastError()); return 1; }

    char hdr[1024];
    int hl = snprintf(hdr, sizeof hdr,
        "%s %s HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer %s\r\n"
        "Content-Type: application/json\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
        body ? "POST" : "GET", argv[3], argv[2], blen);
    DWORD w;
    WriteFile(h, hdr, hl, &w, NULL);
    if (body) WriteFile(h, body, blen, &w, NULL);

    size_t cap = 1 << 20, len = 0;
    char *resp = malloc(cap);
    for (;;) {
        DWORD r = 0;
        if (len + 65536 > cap) { cap *= 2; resp = realloc(resp, cap); }
        if (!ReadFile(h, resp + len, 65536, &r, NULL) || r == 0) break;
        len += r;
        // fin de respuesta con Content-Length conocido
        resp[len] = 0;
        char *he = strstr(resp, "\r\n\r\n");
        if (he) {
            char *cl = strstr(resp, "ontent-Length: ");
            if (cl && cl < he) {
                size_t want = (size_t)(he + 4 - resp) + strtoul(cl + 15, NULL, 10);
                if (len >= want) break;
            }
        }
    }
    resp[len] = 0;
    char *he = strstr(resp, "\r\n\r\n");
    fwrite(he ? he + 4 : resp, 1, he ? len - (he + 4 - resp) : len, stdout);
    printf("\n");
    CloseHandle(h);
    return 0;
}
