
#include "kernel/include/types.h"
#include "user.h"

static char statbuf[4096];

int
main(void)
{
  printf("========== SCHEDULER STAT ==========\n");

  int n = sched_stat(statbuf, (int)sizeof(statbuf));

  if(n < 0) {
    printf("statcollect: FAILED\n");
    exit(1);
  }

  printf("%s", statbuf);

  printf("STAT RESULT: PASS\n");
  printf("STAT BYTES: %d\n", n);

  exit(0);
}
