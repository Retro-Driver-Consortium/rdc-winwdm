/* k2kget.c - lane kmdf2k guest test tool (rig code, not a driver).
 * K2KGET get N    HTTP/1.0 GET /source?n=N from 192.168.77.1:80, checks the 0x20..0x7E pattern
 * K2KGET put N    HTTP/1.0 POST of N pattern bytes; prints the server's answer text
 * Winsock 1.1 only, so one image runs on Windows 2000 and later. */
#include <winsock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int connect_host(SOCKET *out)
{
    WSADATA w; struct sockaddr_in a; SOCKET s;
    if (WSAStartup(0x0101, &w)) return 1;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return 2;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(80); a.sin_addr.s_addr = inet_addr("192.168.77.1");
    if (connect(s, (struct sockaddr *)&a, sizeof a)) return 3;
    *out = s;
    return 0;
}

static int sendall(SOCKET s, const char *p, int n)
{
    while (n > 0) { int k = send(s, p, n, 0); if (k <= 0) return 1; p += k; n -= k; }
    return 0;
}

int main(int argc, char **argv)
{
    SOCKET s; long n; int rc; char buf[4096]; DWORD t0 = GetTickCount();
    if (argc < 3) return 9;
    n = atol(argv[2]);
    rc = connect_host(&s);
    if (rc) { printf("K2K %s %ld CONNECT-FAIL %d wsa %d\n", argv[1], n, rc, WSAGetLastError()); return 1; }
    if (!strcmp(argv[1], "get")) {
        long got = 0, bad = 0, body = 0; int hdr = 1; char head[1024]; int hl = 0, k, i; long off = 0;
        sprintf(buf, "GET /source?n=%ld HTTP/1.0\r\n\r\n", n);
        if (sendall(s, buf, (int)strlen(buf))) { printf("K2K get %ld SEND-FAIL\n", n); return 1; }
        while ((k = recv(s, buf, sizeof buf, 0)) > 0) {
            for (i = 0; i < k; ++i) {
                if (hdr) {
                    if (hl < (int)sizeof head - 1) head[hl++] = buf[i];
                    if (hl >= 4 && !memcmp(head + hl - 4, "\r\n\r\n", 4)) hdr = 0;
                } else {
                    if ((unsigned char)buf[i] != 0x20 + (off % 95)) ++bad;
                    ++off; ++body;
                }
            }
            got += k;
        }
        printf("K2K get %ld %s body %ld bad %ld ms %lu\n", n, (body == n && !bad) ? "OK" : "BAD", body, bad, GetTickCount() - t0);
    } else {
        char *data = malloc(n ? n : 1); long i; int k; char reply[1024]; int rl = 0;
        for (i = 0; i < n; ++i) data[i] = (char)(0x20 + (i % 95));
        sprintf(buf, "POST /upload HTTP/1.0\r\nContent-Length: %ld\r\n\r\n", n);
        if (sendall(s, buf, (int)strlen(buf)) || sendall(s, data, (int)n)) { printf("K2K put %ld SEND-FAIL\n", n); return 1; }
        while ((k = recv(s, buf, sizeof buf, 0)) > 0) if (rl + k < (int)sizeof reply) { memcpy(reply + rl, buf, k); rl += k; }
        reply[rl] = 0;
        printf("K2K put %ld ms %lu REPLY-BEGIN\n%s\nK2K REPLY-END\n", n, GetTickCount() - t0, reply);
    }
    closesocket(s);
    return 0;
}
