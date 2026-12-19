// schedbench.c —— C组统一调度基准测试程序
//
// 设计目标：
//   1. 一个程序覆盖 CPU / IO / 混合 / 同权公平 / 权重份额 五类场景；
//   2. 复用 loadtest / mfqtest 的 fork+pipe 同步模式与内核 CSTAT 统计接口；
//   3. 每轮输出可解析的 SBENCH 标记（START / WORKER / RESULT），
//      记录工作进程 PID、测试参数、运行窗口、完成情况；
//   4. 支持 yieldgame（主动让出），为 stress（压力测试）预留扩展位。
//
// 统计口径：本程序不自行计算调度指标，全部依赖内核在进程退出时输出的
//   CSTAT pid=<pid> name=<name> wait=.. response=.. turnaround=.. cpu=.. dispatches=..
// 这样与既有 18 项正式实验的统计来源保持一致，便于复用解析脚本。

#include "kernel/include/types.h"
#include "user.h"

// ---------------------------------------------------------------------------
// 基础工具
// ---------------------------------------------------------------------------

static int
burn_with_yield(int ticks, int voluntary)
{
  int start = uptime();
  volatile uint64 work = 0;
  while (uptime() - start < ticks) {
    for (int i = 0; i < 10000; i++)
      work += i;
    if (voluntary && yield() != 0)
      return 1;
  }
  return 0;
}

static void
cpu_burn(int ticks)
{
  burn_with_yield(ticks, 0);
}

// 记录一个工作进程的元信息（供日志解析）
static void
sbench_worker(int pid, const char *role, int nice)
{
  printf("SBENCH WORKER pid=%d role=%s nice=%d\n", pid, role, nice);
}

// ---------------------------------------------------------------------------
// 场景实现
// ---------------------------------------------------------------------------

// CPU 密集：workers 个进程各自 burn ticks 时间
static int
run_cpu(int workers, int ticks)
{
  int started = 0, failed = 0;
  int begin = uptime();

  printf("SBENCH START scenario=cpu workers=%d ticks=%d window=%d\n",
         workers, ticks, begin);

  for (int i = 0; i < workers; i++) {
    int pid = fork();
    if (pid < 0) { failed = 1; break; }
    if (pid == 0) { cpu_burn(ticks); exit(0); }
    started++;
    sbench_worker(pid, "worker", 0);
  }

  for (int i = 0; i < started; i++) {
    int status;
    if (wait(&status) < 0 || status != 0)
      failed = 1;
  }

  printf("SBENCH RESULT scenario=cpu workers=%d status=%s elapsed_ticks=%d\n",
         started, failed ? "FAIL" : "PASS", uptime() - begin);
  return failed;
}

// IO 阻塞：workers 个进程各做 rounds 轮管道阻塞读/写
static int
run_io(int workers, int rounds)
{
  int data[workers][2];
  int ready[2];
  int started = 0, failed = 0;
  int begin = uptime();

  for (int i = 0; i < workers; i++) {
    if (pipe(data[i]) < 0) {
      printf("SBENCH pipe FAILED\n");
      for (int j = 0; j < i; j++) { close(data[j][0]); close(data[j][1]); }
      return 1;
    }
  }
  if (pipe(ready) < 0) {
    for (int i = 0; i < workers; i++) { close(data[i][0]); close(data[i][1]); }
    return 1;
  }

  printf("SBENCH START scenario=io workers=%d rounds=%d window=%d\n",
         workers, rounds, begin);

  for (int i = 0; i < workers; i++) {
    int pid = fork();
    if (pid < 0) { failed = 1; break; }
    if (pid == 0) {
      char id = (char)i, token;
      close(ready[0]);
      for (int j = 0; j < workers; j++) {
        close(data[j][1]);
        if (j != i) close(data[j][0]);
      }
      for (int r = 0; r < rounds; r++) {
        if (write(ready[1], &id, 1) != 1) exit(1);
        if (read(data[i][0], &token, 1) != 1) exit(1);
      }
      close(data[i][0]);
      close(ready[1]);
      exit(0);
    }
    started++;
    sbench_worker(pid, "worker", 0);
  }

  close(ready[1]);
  for (int i = 0; i < workers; i++) close(data[i][0]);

  for (int n = 0; n < started * rounds; n++) {
    char id, token = 'x';
    if (read(ready[0], &id, 1) != 1) { failed = 1; break; }
    int index = (int)id;
    if (index < 0 || index >= started) { failed = 1; break; }
    sleep(1);
    if (write(data[index][1], &token, 1) != 1) { failed = 1; break; }
  }

  for (int i = 0; i < workers; i++) close(data[i][1]);
  close(ready[0]);

  for (int i = 0; i < started; i++) {
    int status;
    if (wait(&status) < 0 || status != 0) failed = 1;
  }

  printf("SBENCH RESULT scenario=io workers=%d status=%s elapsed_ticks=%d\n",
         started, failed ? "FAIL" : "PASS", uptime() - begin);
  return failed;
}

// 混合：1 个长任务 + 3 个短任务，通过 gate 同步后同时开跑
static int
run_mixed(int long_dur, int short_dur)
{
  enum { SHORTS = 3, WORKERS = 4 };
  int gate[2];
  int started = 0, failed = 0;
  int begin = uptime();

  if (pipe(gate) < 0) return 1;

  printf("SBENCH START scenario=mixed long=%d short=%d window=%d\n",
         long_dur, short_dur, begin);

  for (int i = 0; i < WORKERS; i++) {
    int pid = fork();
    if (pid < 0) { failed = 1; break; }
    if (pid == 0) {
      close(gate[1]);
      char token;
      if (read(gate[0], &token, 1) != 1) exit(1);
      close(gate[0]);
      cpu_burn(i == 0 ? long_dur : short_dur);
      exit(0);
    }
    started++;
    sbench_worker(pid, i == 0 ? "long" : "short", 0);
  }

  close(gate[0]);
  for (int i = 0; i < started; i++) {
    char token = 'x';
    if (write(gate[1], &token, 1) != 1) failed = 1;
  }
  close(gate[1]);

  for (int i = 0; i < started; i++) {
    int status;
    if (wait(&status) < 0 || status != 0) failed = 1;
  }

  printf("SBENCH RESULT scenario=mixed status=%s elapsed_ticks=%d\n",
         failed ? "FAIL" : "PASS", uptime() - begin);
  return failed;
}

// 同权公平：workers 个相同 nice 的进程同时开跑 burn，测量 CPU 份额是否均匀
static int
run_fair(int workers, int ticks, int nice_val, int yieldgame)
{
  const char *scenario = yieldgame ? "yieldgame" : "fair";
  int gate[2];
  int started = 0, failed = 0;
  int begin = uptime();

  if (pipe(gate) < 0) return 1;

  printf("SBENCH START scenario=%s workers=%d ticks=%d nice=%d window=%d\n",
         scenario, workers, ticks, nice_val, begin);

  for (int i = 0; i < workers; i++) {
    int pid = fork();
    if (pid < 0) { failed = 1; break; }
    if (pid == 0) {
      close(gate[1]);
      char token;
      if (read(gate[0], &token, 1) != 1) exit(1);
      close(gate[0]);
      if (nice(nice_val) != 0) exit(2);
      exit(burn_with_yield(ticks, yieldgame && i == 0));
    }
    started++;
    sbench_worker(pid, yieldgame ? (i == 0 ? "yielder" : "cpu") : "worker", nice_val);
  }

  close(gate[0]);
  for (int i = 0; i < started; i++) {
    char token = 'x';
    if (write(gate[1], &token, 1) != 1) failed = 1;
  }
  close(gate[1]);

  for (int i = 0; i < started; i++) {
    int status;
    if (wait(&status) < 0 || status != 0) failed = 1;
  }

  printf("SBENCH RESULT scenario=%s workers=%d status=%s elapsed_ticks=%d\n",
         scenario, started, failed ? "FAIL" : "PASS", uptime() - begin);
  return failed;
}

// 权重份额：两个不同 nice 的进程竞争 CPU。
// CSTAT 覆盖进程全程，包含初始队列、暖机与结束阶段。
static int
run_weight(int nice_lo, int nice_hi, int ticks)
{
  enum { WORKERS = 2 };
  int gate[2];
  int started = 0, failed = 0;
  int begin = uptime();

  if (pipe(gate) < 0) return 1;

  printf("SBENCH START scenario=weight nice_lo=%d nice_hi=%d ticks=%d window=%d\n",
         nice_lo, nice_hi, ticks, begin);

  int nices[WORKERS] = { nice_lo, nice_hi };
  for (int i = 0; i < WORKERS; i++) {
    int pid = fork();
    if (pid < 0) { failed = 1; break; }
    if (pid == 0) {
      close(gate[1]);
      char token;
      if (read(gate[0], &token, 1) != 1) exit(1);
      close(gate[0]);
      if (nice(nices[i]) != 0) exit(2);   // RR 模式 nice 返回 -1，标记失败
      cpu_burn(ticks);
      exit(0);
    }
    started++;
    sbench_worker(pid, i == 0 ? "nice_lo" : "nice_hi", nices[i]);
  }

  close(gate[0]);
  for (int i = 0; i < started; i++) {
    char token = 'x';
    if (write(gate[1], &token, 1) != 1) failed = 1;
  }
  close(gate[1]);

  for (int i = 0; i < started; i++) {
    int status;
    if (wait(&status) < 0 || status != 0) failed = 1;
  }

  printf("SBENCH RESULT scenario=weight status=%s elapsed_ticks=%d\n",
         failed ? "FAIL" : "PASS", uptime() - begin);
  return failed;
}

// 导出当前内核调度统计表（复用 sched_stat 接口，等价于 statcollect 的核心）
static int
dump_stat(void)
{
  static char buf[4096];
  int n = sched_stat(buf, (int)sizeof(buf));
  if (n < 0) { printf("SBENCH STAT FAILED\n"); return 1; }
  printf("%s", buf);
  printf("SBENCH STAT BYTES=%d\n", n);
  return 0;
}

// ---------------------------------------------------------------------------
// 入口
// ---------------------------------------------------------------------------

static void
usage(void)
{
  printf("Usage: schedbench <scenario> [args]\n");
  printf("  cpu <workers> <ticks>              CPU 密集\n");
  printf("  io <workers> <rounds>              IO 阻塞\n");
  printf("  mixed [long] [short]               1 长 + 3 短（默认 160/24）\n");
  printf("  fair <workers> <ticks> [nice]      同权公平性（默认 nice=0）\n");
  printf("  weight <nice_lo> <nice_hi> <ticks> MFQ 权重份额（2 进程）\n");
  printf("  stat                               导出调度统计表\n");
  printf("  stress <workers> <ticks>           压力测试（预留，等价 cpu 大批量）\n");
  printf("  yieldgame [ticks]                   同权对比主动让出与 CPU 密集（默认 100）\n");
}

int
main(int argc, char **argv)
{
  if (argc < 2) { usage(); exit(1); }

  const char *sc = argv[1];

  if (strcmp(sc, "cpu") == 0) {
    if (argc < 4) { usage(); exit(1); }
    exit(run_cpu(atoi(argv[2]), atoi(argv[3])));
  }

  if (strcmp(sc, "io") == 0) {
    if (argc < 4) { usage(); exit(1); }
    exit(run_io(atoi(argv[2]), atoi(argv[3])));
  }

  if (strcmp(sc, "mixed") == 0) {
    int l = argc >= 3 ? atoi(argv[2]) : 160;
    int s = argc >= 4 ? atoi(argv[3]) : 24;
    exit(run_mixed(l, s));
  }

  if (strcmp(sc, "fair") == 0) {
    if (argc < 4) { usage(); exit(1); }
    int n = argc >= 5 ? atoi(argv[4]) : 0;
    exit(run_fair(atoi(argv[2]), atoi(argv[3]), n, 0));
  }

  if (strcmp(sc, "weight") == 0) {
    if (argc < 5) { usage(); exit(1); }
    exit(run_weight(atoi(argv[2]), atoi(argv[3]), atoi(argv[4])));
  }

  if (strcmp(sc, "stat") == 0)
    exit(dump_stat());

  if (strcmp(sc, "stress") == 0) {
    // 压力测试预留：等价于大规模 CPU 密集负载，用于长时/高并发压测
    if (argc < 4) { usage(); exit(1); }
    exit(run_cpu(atoi(argv[2]), atoi(argv[3])));
  }

  if (strcmp(sc, "yieldgame") == 0) {
    int ticks = argc >= 3 ? atoi(argv[2]) : 100;
    if (ticks <= 0) { usage(); exit(1); }
    exit(run_fair(2, ticks, 0, 1));
  }

  usage();
  exit(1);
}
