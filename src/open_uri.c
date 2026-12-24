/* open_uri.c - research: open a ShellUI deeplink (default: the Create menu).
 * Result: /data/rec_open_uri.log. GPL-3.0-or-later. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef URI
#define URI "pscapturemenu:main"
#endif
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(int *);
int sceShellCoreUtilLaunchByUri(const char *, void *);

int main(void)
{
    int user = -1;
    sceUserServiceInitialize(NULL);
    int r0 = sceUserServiceGetForegroundUser(&user);
    struct { uint32_t size; int32_t user; uint8_t pad[56]; } p;
    memset(&p, 0, sizeof p);
    p.size = 8;
    p.user = user;
    int rc = sceShellCoreUtilLaunchByUri(URI, &p);
    FILE *f = fopen("/data/rec_open_uri.log", "a");
    if (f) {
        fprintf(f, "%s user rc=%#x launch rc=%#x\n", URI, r0, rc);
        fclose(f);
    }
    return 0;
}
