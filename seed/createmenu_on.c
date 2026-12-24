#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
int sceKernelSendNotificationRequest(int, void *, size_t, int);
typedef struct { char unused[45]; char message[3075]; } notify_request_t;
static void say(const char *m) { notify_request_t r; memset(&r, 0, sizeof r); snprintf(r.message, sizeof r.message, "%s", m); sceKernelSendNotificationRequest(0, &r, sizeof r, 0); }
int main(void) {
  char out[600] = "rec_helper: ", buf[256];
  const char *cmds[] = {"CREATEMENU on\n", "STATUS\n"};
  for (int i = 0; i < 2; i++) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(9787); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, sizeof a)) { say("rec_helper: not running"); close(s); return 1; }
    write(s, cmds[i], strlen(cmds[i]));
    int n = read(s, buf, sizeof buf - 1); buf[n > 0 ? n : 0] = 0; close(s);
    strncat(out, buf, sizeof out - strlen(out) - 2); strcat(out, " ");
  }
  say(out);
  return 0;
}
