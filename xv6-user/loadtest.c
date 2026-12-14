
#include "kernel/include/types.h"
#include "user.h"

#define CPU_WORKERS 4
#define CPU_TICKS 500
#define IO_ROUNDS 8

// CPU 密集型负载
static void
cpu_burn(int ticks)
{
  int start = uptime();
  volatile uint64 work = 0;

  while(uptime() - start < ticks) {
    for(int i = 0; i < 10000; i++)
      work += i;
  }
}

// I/O 阻塞型负载
static int
io_test(void)
{
  int data[CPU_WORKERS][2];
  int ready[2];
  int started = 0;
  int failed = 0;
  int start = uptime();

  // 创建每个工作进程独立的数据管道
  for(int i = 0; i < CPU_WORKERS; i++) {
    if(pipe(data[i]) < 0) {
      printf("CLOAD pipe FAILED\n");
      for(int j = 0; j < i; j++) {
        close(data[j][0]);
        close(data[j][1]);
      }
      return 1;
    }
  }

  // 创建公共就绪通知管道
  if(pipe(ready) < 0) {
    for(int i = 0; i < CPU_WORKERS; i++) {
      close(data[i][0]);
      close(data[i][1]);
    }
    return 1;
  }

  printf("CLOAD START mode=io workers=%d rounds=%d\n",
         CPU_WORKERS, IO_ROUNDS);

  // 创建 I/O 工作进程
  for(int i = 0; i < CPU_WORKERS; i++) {
    int pid = fork();

    if(pid < 0) {
      printf("CLOAD fork FAILED\n");
      failed = 1;
      break;
    }

    if(pid == 0) {
      char id = (char)i;
      char token;

      close(ready[0]);

      for(int j = 0; j < CPU_WORKERS; j++) {
        close(data[j][1]);
        if(j != i)
          close(data[j][0]);
      }

      // 多轮阻塞读取与唤醒
      for(int r = 0; r < IO_ROUNDS; r++) {
        if(write(ready[1], &id, 1) != 1)
          exit(1);

        if(read(data[i][0], &token, 1) != 1)
          exit(1);
      }

      close(data[i][0]);
      close(ready[1]);
      exit(0);
    }

    started++;
    printf("CLOAD worker pid=%d\n", pid);
  }

  // 父进程只负责发送数据
  close(ready[1]);

  for(int i = 0; i < CPU_WORKERS; i++)
    close(data[i][0]);

  // 等待工作进程就绪，再发送数据
  for(int n = 0; n < started * IO_ROUNDS; n++) {
    char id;
    char token = 'x';

    if(read(ready[0], &id, 1) != 1) {
      failed = 1;
      break;
    }

    int index = (int)id;

    if(index < 0 || index >= started) {
      failed = 1;
      break;
    }

    // 留出时间让子进程进入 read 阻塞
    sleep(1);

    if(write(data[index][1], &token, 1) != 1) {
      failed = 1;
      break;
    }
  }

  // 关闭管道
  for(int i = 0; i < CPU_WORKERS; i++)
    close(data[i][1]);

  close(ready[0]);

  // 等待所有子进程结束
  for(int i = 0; i < started; i++) {
    int status;
    if(wait(&status) < 0 || status != 0)
      failed = 1;
  }

  int elapsed = uptime() - start;

  printf("CLOAD RESULT mode=io workers=%d rounds=%d elapsed_ticks=%d status=%s\n",
         started, IO_ROUNDS, elapsed,
         failed ? "FAIL" : "PASS");

  return failed;
}

int
main(int argc, char **argv)
{
  if(argc != 2) {
    printf("Usage: loadtest cpu|io\n");
    exit(1);
  }

  if(strcmp(argv[1], "cpu") == 0) {
    int start = uptime();
    int started = 0;
    int failed = 0;

    printf("CLOAD START mode=cpu workers=%d ticks=%d\n",
           CPU_WORKERS, CPU_TICKS);

    for(int i = 0; i < CPU_WORKERS; i++) {
      int pid = fork();

      if(pid < 0) {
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

    for(int i = 0; i < started; i++) {
      int status;
      if(wait(&status) < 0 || status != 0)
        failed = 1;
    }

    printf("CLOAD RESULT mode=cpu workers=%d elapsed_ticks=%d status=%s\n",
           started, uptime() - start,
           failed ? "FAIL" : "PASS");

    exit(failed);
  }

  if(strcmp(argv[1], "io") == 0)
    exit(io_test());

  printf("Usage: loadtest cpu|io\n");
  exit(1);
}
