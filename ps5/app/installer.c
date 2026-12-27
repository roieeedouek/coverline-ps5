// Payload for elfldr that puts the app into /data/homebrew/<title>, where ShadowMount
// finds it. The files come from send.py over port 9197. Progress goes back over the
// connection that sent the payload.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOT "/data/homebrew/" TITLE
#define BLOCK (1 << 20)
static uint8_t buffer[BLOCK];
static uint32_t table[256];

static uint32_t crc32_of(uint32_t c, const uint8_t *p, size_t n) {
    if (!table[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0); table[i] = v; }
    c = ~c;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}
static int say(int s, const char *t) { return write(s, t, strlen(t)) < 0; }
static int line(int s, char *to, int n) {
    int i = 0;
    while (i < n - 1) { if (read(s, to + i, 1) != 1) return 1; if (to[i] == '\n') break; i++; }
    to[i] = 0;
    return 0;
}
/** Already there, byte for byte. */
static int same(const char *path, long size, uint32_t crc) {
    struct stat st;
    if (stat(path, &st) || st.st_size != size) return 0;
    int f = open(path, O_RDONLY);
    if (f < 0) return 0;
    uint32_t c = 0;
    ssize_t n;
    while ((n = read(f, buffer, BLOCK)) > 0) c = crc32_of(c, buffer, n);
    close(f);
    return c == crc;
}
static int receive(int s, const char *path, long size, uint32_t crc) {
    char part[300];
    snprintf(part, sizeof part, "%s.part", path);
    int f = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (f < 0) { printf("cannot create %s: %s\n", part, strerror(errno)); return 1; }
    uint32_t c = 0;
    for (long done = 0; done < size;) {
        long want = size - done < BLOCK ? size - done : BLOCK, got = 0;
        while (got < want) { ssize_t n = read(s, buffer + got, want - got); if (n <= 0) { printf("connection lost\n"); goto bad; } got += n; }
        for (long put = 0; put < got;) { ssize_t n = write(f, buffer + put, got - put); if (n <= 0) { printf("cannot write %s: %s\n", part, strerror(errno)); goto bad; } put += n; }
        c = crc32_of(c, buffer, got);
        done += got;
    }
    if (c != crc) { printf("%s arrived damaged\n", path); goto bad; }
    fchmod(f, 0777);
    if (fsync(f) | close(f) | rename(part, path)) { printf("cannot finish %s: %s\n", path, strerror(errno)); unlink(part); return 1; }
    return 0;
bad:
    close(f);
    unlink(part);
    return 1;
}

int main(void) {
    struct stat st;
    if (!stat(ROOT, &st)) { // only ever update our own folder
        char old[4096] = {0};
        int f = open(ROOT "/sce_sys/param.json", O_RDONLY);
        if (f >= 0) { read(f, old, sizeof old - 1); close(f); }
        if (!strstr(old, "COVERLINEPIER900")) { printf("%s belongs to something else. Nothing changed.\n", ROOT); return 1; }
        printf("Updating Coverline\n");
    } else printf("Installing Coverline\n");
    mkdir("/data/homebrew", 0777);
    mkdir(ROOT, 0777);
    mkdir("/data/coverline", 0777); // settings and log
    chmod("/data/coverline", 0777);

    int l = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(9197), .sin_addr.s_addr = INADDR_ANY};
    struct timeval limit = {30, 0};
    setsockopt(l, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1)) { printf("cannot listen: %s\n", strerror(errno)); return 1; }
    int s = accept(l, 0, 0);
    close(l);
    if (s < 0) { printf("nothing was sent\n"); return 1; }
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    char text[256], name[200], path[280];
    for (;;) {
        long size;
        uint32_t crc;
        if (line(s, text, sizeof text) || sscanf(text, "%ld %u %199s", &size, &crc, name) != 3) { printf("FAILED\n"); return 1; }
        if (!strcmp(name, ".")) break;
        if (strstr(name, "..") || *name == '/' || size < 0) { say(s, "bad name\n"); return 1; }
        snprintf(path, sizeof path, "%s/%s", ROOT, name);
        for (char *p = path + strlen(ROOT) + 1; (p = strchr(p, '/')); p++) { *p = 0; mkdir(path, 0777); chmod(path, 0777); *p = '/'; }
        if (same(path, size, crc)) { printf("%10ld  %s (unchanged)\n", size, name); if (say(s, "have\n")) return 1; continue; }
        if (say(s, "send\n") || receive(s, path, size, crc)) { say(s, "FAILED on the console\n"); printf("FAILED\n"); return 1; }
        printf("%10ld  %s\n", size, name);
        if (say(s, "done\n")) return 1;
    }
    say(s, "Everything arrived.\n");
    close(s);
    puts("Installed. ShadowMount will add it to the home screen.");
    return 0;
}
