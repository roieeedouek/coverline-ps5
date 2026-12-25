// Payload for elfldr that unpacks the app into /data/homebrew/<title>, where
// ShadowMount finds it. Progress goes back over the connection that sent it.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOT "/data/homebrew/" TITLE
#define FILE_(name, path)                                                                                     \
    __asm__(".section .rodata\n.balign 16\n.global " #name "\n" #name ":\n.incbin \"" APP "/" path "\"\n.global " #name \
            "_end\n" #name "_end:\n.previous\n");                                                               \
    extern const char name[], name##_end[];
FILE_(eboot, "eboot.bin")
FILE_(libc, "sce_module/libc.prx")
FILE_(icon, "sce_sys/icon0.png")
FILE_(param, "sce_sys/param.json")

static int put(const char *path, const char *from, const char *to) {
    char temporary[256];
    snprintf(temporary, sizeof temporary, "%s.part", path);
    int f = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (f < 0) { printf("cannot create %s: %s\n", temporary, strerror(errno)); return 1; }
    size_t size = to - from, done = 0;
    while (done < size) {
        ssize_t n = write(f, from + done, size - done);
        if (n <= 0) { printf("cannot write %s: %s\n", temporary, strerror(errno)); close(f); unlink(temporary); return 1; }
        done += n;
    }
    fchmod(f, 0777);
    if (fsync(f) | close(f) | rename(temporary, path)) { printf("cannot finish %s: %s\n", path, strerror(errno)); return 1; }
    printf("%8zu  %s\n", size, path);
    return 0;
}

int main(void) {
    struct stat s;
    if (!stat(ROOT, &s)) { // only ever update our own folder
        char old[4096] = {0};
        int f = open(ROOT "/sce_sys/param.json", O_RDONLY);
        if (f >= 0) { read(f, old, sizeof old - 1); close(f); }
        if (!strstr(old, "COVERLINEPIER900")) { printf("%s belongs to something else. Nothing changed.\n", ROOT); return 1; }
        printf("Updating Coverline\n");
    } else printf("Installing Coverline\n");
    mkdir("/data/homebrew", 0777);
    mkdir(ROOT, 0777);
    mkdir(ROOT "/sce_sys", 0777);
    mkdir(ROOT "/sce_module", 0777);
    mkdir("/data/coverline", 0777); // settings and log
    chmod("/data/coverline", 0777);
    int bad = put(ROOT "/sce_module/libc.prx", libc, libc_end) || put(ROOT "/eboot.bin", eboot, eboot_end) ||
              put(ROOT "/sce_sys/icon0.png", icon, icon_end) || put(ROOT "/sce_sys/param.json", param, param_end);
    puts(bad ? "FAILED" : "Installed. ShadowMount will add it to the home screen.");
    return bad;
}
