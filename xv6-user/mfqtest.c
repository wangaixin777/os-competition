#include "kernel/include/types.h"
#include "user.h"

static int
test_wakeup(void)
{
  int ready[2], data[2], status;
  char byte = 'x';

  if(pipe(ready) < 0 || pipe(data) < 0)
    return 1;
  int pid = fork();
  if(pid < 0)
    return 1;
  if(pid == 0){
    close(ready[0]);
    close(data[1]);
    int start = uptime();
    while(uptime() - start < 12)
      ;
    if(write(ready[1], &byte, 1) != 1)
      exit(1);
    close(ready[1]);
    exit(read(data[0], &byte, 1) != 1);
  }

  close(ready[1]);
  close(data[0]);
  printf("mfqtest: wake worker pid=%d\n", pid);
  int failed = read(ready[0], &byte, 1) != 1;
  close(ready[0]);
  if(!failed){
    sleep(4);
    failed = write(data[1], &byte, 1) != 1;
  }
  close(data[1]);
  if(wait(&status) != pid || status != 0)
    failed = 1;
  return failed;
}

static int
test_nice(void)
{
  const int values[] = {-20, 0, 1, 6, 7, 13, 14, 19};
  const int levels[] = {0, 0, 1, 1, 2, 2, 3, 3};

  for(int i = 0; i < sizeof(values) / sizeof(values[0]); i++){
    if(nice(values[i]) != 0 || nice(-21) != -1 || nice(20) != -1){
      printf("mfqtest: unexpected nice return at %d\n", values[i]);
      return 1;
    }
    int pid = fork();
    if(pid < 0)
      return 1;
    if(pid == 0)
      exit(0);
    int status;
    if(wait(&status) != pid || status != 0)
      return 1;
    printf("mfqtest: nice=%d child=%d expected=Q%d\n",
           values[i], pid, levels[i]);
  }
  return 0;
}


// 长短混合型负载测试
static int
test_mixed(void)
{
  enum { WORKERS = 4 };
  int gate[2];
  int started = 0;
  int failed = 0;

  if(pipe(gate) < 0)
    return 1;

  printf("mfqtest: mixed long=1 short=3\n");

  // 创建一个长任务和三个短任务
  for(int i = 0; i < WORKERS; i++){
    int pid = fork();

    if(pid < 0){
      failed = 1;
      break;
    }

    if(pid == 0){
      close(gate[1]);

      char token;
      if(read(gate[0], &token, 1) != 1)
        exit(1);

      close(gate[0]);

      int duration = (i == 0) ? 160 : 24;
      int start = uptime();
      volatile uint64 work = 0;

      while(uptime() - start < duration){
        for(int j = 0; j < 1000; j++)
          work += j;
      }

      exit(0);
    }

    started++;
    printf("mfqtest: %s worker pid=%d\n",
           i == 0 ? "long" : "short", pid);
  }

  // 所有进程创建完成后统一放行
  close(gate[0]);

  for(int i = 0; i < started; i++){
    char token = 'x';
    if(write(gate[1], &token, 1) != 1)
      failed = 1;
  }

  close(gate[1]);

  // 等待所有工作进程结束
  for(int i = 0; i < started; i++){
    int status;
    if(wait(&status) < 0 || status != 0)
      failed = 1;
  }

  printf("mfqtest: mixed %s\n",
         failed ? "FAILED" : "workers finished");

  return failed;
}


// 同级权重份额用例：nice 0 与 nice 10 两个 CPU 密集子进程。
// 两个进程在末端队列 Q3 稳定后，CSTAT 的 cpu 字段应接近 9.31:1。
static int
test_share(void)
{
  enum { WORKERS = 2, DURATION = 320 };
  int gate[2];
  int started = 0;
  int failed = 0;
  const int nices[WORKERS] = {0, 10};

  if(pipe(gate) < 0)
    return 1;

  printf("mfqtest: share nice=0 vs nice=10 duration=%d\n", DURATION);

  for(int i = 0; i < WORKERS; i++){
    int pid = fork();
    if(pid < 0){
      failed = 1;
      break;
    }
    if(pid == 0){
      close(gate[1]);
      char token;
      if(read(gate[0], &token, 1) != 1)
        exit(1);
      close(gate[0]);
      if(nices[i] != 0 && nice(nices[i]) != 0)
        exit(2);
      int start = uptime();
      volatile uint64 work = 0;
      while(uptime() - start < DURATION){
        for(int j = 0; j < 1000; j++)
          work += j;
      }
      exit(0);
    }
    started++;
    printf("mfqtest: share worker pid=%d nice=%d\n", pid, nices[i]);
  }

  close(gate[0]);
  for(int i = 0; i < started; i++){
    char token = 'x';
    if(write(gate[1], &token, 1) != 1)
      failed = 1;
  }
  close(gate[1]);

  for(int i = 0; i < started; i++){
    int status;
    if(wait(&status) < 0 || status != 0)
      failed = 1;
  }

  printf("mfqtest: share %s\n", failed ? "FAILED" : "workers finished");
  return failed;
}

int
main(int argc, char **argv)
{
  if(argc == 2 && strcmp(argv[1], "nice") == 0){
    int failed = test_nice();
    printf("mfqtest: nice %s\n", failed ? "FAILED" : "return checks passed");
    exit(failed);
  }

  if(argc == 2 && strcmp(argv[1], "wake") == 0){
    int failed = test_wakeup();
    printf("mfqtest: wake %s\n", failed ? "FAILED" : "worker finished");
    exit(failed);
  }

  if(argc == 2 && strcmp(argv[1], "mixed") == 0){
  int failed = test_mixed();
  exit(failed);
 }

  if(argc == 2 && strcmp(argv[1], "share") == 0){
    int failed = test_share();
    exit(failed);
  }

  int started = 0;
  int failed = 0;
  int workers = argc == 2 && strcmp(argv[1], "aging") == 0 ? 10 : 2;
  int duration = workers == 2 ? 96 : 256;

  for(int i = 0; i < workers; i++){
    int pid = fork();
    if(pid < 0){
      printf("mfqtest: fork failed\n");
      failed = 1;
      break;
    }
    if(pid == 0){
      int start = uptime();
      while(uptime() - start < duration)
        ;
      exit(0);
    }
    started++;
    printf("mfqtest: worker pid=%d\n", pid);
  }

  for(int i = 0; i < started; i++){
    int status;
    if(wait(&status) < 0 || status != 0)
      failed = 1;
  }

  printf("mfqtest: %s\n", failed ? "FAILED" : "workers finished");
  exit(failed);
}
