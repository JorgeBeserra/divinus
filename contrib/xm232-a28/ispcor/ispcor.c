/* ispcor: manda a cor (comando 21) ao isp do vendor pela fila de
 * mensagens /tmp/ispmsg, como o Sofia faz.
 * uso: ispcor brilho contraste saturacao matiz [nitidez16] [p6]  (0..100) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>

struct ispmsg { long mtype; int cmd, arg8, n, p[40]; };

int main(int argc, char **argv) {
  struct ispmsg m;
  int id;
  const char *path = getenv("ISPMSG") ? getenv("ISPMSG") : "/tmp/ptzst/tmp/ispmsg";
  key_t k = ftok(path, 0x10);

  if (argc < 5) { fprintf(stderr, "uso: %s b c s h [acut] [p6]\n", argv[0]); return 1; }
  if (k == -1 || (id = msgget(k, 0)) < 0) { perror("msgget"); return 1; }
  memset(&m, 0, sizeof(m));
  memcpy(&m.mtype, "ISPM", 4);
  m.cmd = 21;
  m.n = 6;
  for (int i = 0; i < 4; i++) m.p[i] = atoi(argv[1 + i]);
  m.p[4] = argc > 5 ? strtol(argv[5], NULL, 0) : 0x0f08;
  m.p[5] = argc > 6 ? strtol(argv[6], NULL, 0) : 0;
  if (msgsnd(id, &m, 0xac, IPC_NOWAIT) < 0) { perror("msgsnd"); return 1; }
  printf("ok b%d c%d s%d h%d acut 0x%x p6 %d\n", m.p[0], m.p[1], m.p[2], m.p[3], m.p[4], m.p[5]);
  return 0;
}
