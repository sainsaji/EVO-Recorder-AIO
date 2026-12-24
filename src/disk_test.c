/* Can the disks keep up with Maximum quality (12.5 MB/s)? Writes 400 MB in 1 MB
 * pieces to the console and to USB like rec_helper's writer does, logs the speed
 * and the longest single write, deletes its file. Log: /data/evo/disk_test.log */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(void)
{
    static const char *path[] = {"/data/evo/recordings/disk_test.tmp",
                                 "/mnt/usb0/evo_recordings/disk_test.tmp"};
    FILE *log = fopen("/data/evo/disk_test.log", "w");
    char *b = malloc(1 << 20);
    if (!log || !b)
        return 1;
    for (int i = 0; i < 1 << 20; ++i)
        b[i] = (char)(i * 2654435761u >> 24);
    for (int p = 0; p < 2; ++p) {
        int fd = open(path[p], O_WRONLY | O_CREAT | O_EXCL, 0666), n = 0;
        if (fd < 0) {
            fprintf(log, "%s: cannot create\n", path[p]);
            continue;
        }
        double t0 = now(), worst = 0;
        for (; n < 400; ++n) {
            double t = now();
            if (write(fd, b, 1 << 20) != 1 << 20)
                break;
            t = now() - t;
            if (t > worst)
                worst = t;
        }
        double w = now() - t0;
        fsync(fd);
        double s = now() - t0;
        close(fd);
        unlink(path[p]);
        fprintf(log, "%s: %d MB, %.0f MB/s, %.0f MB/s with sync, longest write %.0f ms\n",
                path[p], n, n / w, n / s, worst * 1000);
        fflush(log);
    }
    fprintf(log, "done\n");
    fclose(log);
    return 0;
}
