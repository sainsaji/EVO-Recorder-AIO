/* recrelay: LAN port 9788 -> rec_helper on 127.0.0.1:9787, one line per connection */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
int sceKernelSetProcessName(const char *);
static int ask(const char *line, char *out, int cap) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(9787); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, (struct sockaddr *)&a, sizeof a)) { close(s); return snprintf(out, cap, "ERR rec_helper not running\n"); }
  write(s, line, strlen(line));
  int n = 0, r;
  while (n < cap - 1 && (r = read(s, out + n, cap - 1 - n)) > 0) { n += r; if (out[n - 1] == '\n') break; }
  out[n] = 0; close(s); return n;
}
int main(void) {
  sceKernelSetProcessName("RecRelay");
  int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(9788); a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 4)) return 1;
  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) continue;
    char line[512], out[2048]; int n = 0, r;
    while (n < (int)sizeof line - 2 && (r = read(c, line + n, sizeof line - 2 - n)) > 0) { n += r; if (line[n - 1] == '\n') break; }
    line[n] = 0;
    if (n && line[n - 1] != '\n') strcat(line, "\n");
    if (!strncmp(line, "RELAYQUIT", 9)) { write(c, "bye\n", 4); close(c); break; }
    int m = ask(line, out, sizeof out);
    write(c, out, m); close(c);
  }
  close(ls);
  return 0;
}
