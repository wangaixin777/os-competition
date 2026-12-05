
#include "kernel/include/types.h"
#include "user.h"

#define CPU_WORKERS 4
#define CPU_TICKS 500

// CPU 密集型工作负载
static void
cpu_burn(int ticks)
{
  int start = uptime();
  volatile uint64 work = 0;

  while(uptime() - start < ticks) {
    for(int i = 0; i < 10000; i++) {
      work += i;
    }
  }
}

int
main(int argc, char **argv)
{
  if(argc != 2 || strcmp(argv[1], "cpu") != 0) {
    printf("Usage: loadtest cpu\n");
    exit(1);
  }

  int start = uptime();
  int started = 0;
  int failed = 0;

  printf("CLOAD START mode=cpu workers=%d ticks=%d\n",
         CPU_WORKERS, CPU_TICKS);

  // 创建多个 CPU 密集型进程
  for(int i = 0; i < CPU_WORKERS; i++) {
    int pid = fork();

    if(pid < 0) {
      printf("CLOAD fork FAILED\n");
      failed = 1;
      break;
    }

    if(pid == 0) {
      cpu_burn(CPU_TICKS);
      exit(0);
    }

    started++;
    printf("CLOAD worker pid=%d\n", pid);
  }

  // 等待所有工作进程结束
  for(int i = 0; i < started; i++) {
    int status;
    int pid = wait(&status);

    if(pid < 0 || status != 0) {
      failed = 1;
    }
  }

  int elapsed = uptime() - start;

  printf("CLOAD RESULT mode=cpu workers=%d elapsed_ticks=%d status=%s\n",
         started, elapsed, failed ? "FAIL" : "PASS");

  exit(failed);
}
