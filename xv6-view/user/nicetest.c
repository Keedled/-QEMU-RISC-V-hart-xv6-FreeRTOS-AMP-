#include "kernel/types.h"
#include "user/user.h"

static void
check(int delta, int want)
{
  int got = nice(delta);
  if(got != want){
    fprintf(2, "FAIL: nice(%d) got %d, want %d\n", delta, got, want);
    exit(1);
  }
}

static void
fail(char *msg)
{
  fprintf(2, "FAIL: %s\n", msg);
  exit(1);
}

// 跨进程设优先级实验（验证 RUNNABLE 立即摘除重入队）：
// 两个子进程先阻塞在各自的“启动管道”上；父进程趁它们 SLEEPING 时
// 设好基准优先级 base，再按 first、second 的顺序写启动字节，使它们
// 以确定的顺序进入就绪队列。此时父进程为最高优先级 0，不会被抢占，
// 调用 setpriority 把 target 子进程改为 newprio 后阻塞读结果管道，
// 用两个字节的到达顺序判断新优先级是否“立即生效”。
// 若只是延迟生效（不重入队），执行顺序仍按旧队列 FIFO，结果必然不同。
static void
ordercheck(int base, char first, char second, char target, int newprio, char *want)
{
  int out[2];
  int start[2][2];
  int pid[2];
  char tag[2] = {first, second};

  if(pipe(out) < 0)
    fail("pipe");
  for(int i = 0; i < 2; i++){
    if(pipe(start[i]) < 0)
      fail("pipe");
    pid[i] = fork();
    if(pid[i] == 0){
      char c;
      close(start[i][1]);
      if(read(start[i][0], &c, 1) != 1)
        exit(1);
      write(out[1], &tag[i], 1);
      exit(0);
    }
    close(start[i][0]);
  }

  // 等两个子进程都阻塞在启动管道上（SLEEPING）。
  sleep(10);
  for(int i = 0; i < 2; i++)
    if(setpriority(pid[i], base) != base)
      fail("setpriority base");

  // 按 first、second 顺序唤醒，决定入队顺序。
  char c = 'x';
  write(start[0][1], &c, 1);
  write(start[1][1], &c, 1);

  int t = target == first ? 0 : 1;
  if(setpriority(pid[t], newprio) != newprio)
    fail("setpriority target");

  // 逐字节读，保证按写入（即执行）顺序到达。
  char buf[2];
  for(int i = 0; i < 2; i++)
    if(read(out[0], &buf[i], 1) != 1)
      fail("read order");
  close(out[0]);
  close(out[1]);
  for(int i = 0; i < 2; i++)
    close(start[i][1]);
  wait(0);
  wait(0);
  if(buf[0] != want[0] || buf[1] != want[1]){
    fprintf(2, "FAIL: order got %c%c, want %s\n", buf[0], buf[1], want);
    exit(1);
  }
}

static void
crosstest(void)
{
  // 错误处理与边界 clamp（与 nice 语义一致）。
  if(setpriority(99999, 0) != -1)
    fail("nonexistent pid");
  if(setpriority(getpid(), 1) != 1)
    fail("set self");
  if(nice(0) != 1)
    fail("nice(0) after setpriority");
  if(setpriority(getpid(), 100) != 3)
    fail("clamp high");
  if(setpriority(getpid(), -5) != 0)
    fail("clamp low");
  setpriority(getpid(), 2);

  // ZOMBIE / 已回收的进程不可设优先级。
  int pid = fork();
  if(pid == 0)
    exit(0);
  sleep(5);   // 让子进程运行并退出，成为 ZOMBIE
  if(setpriority(pid, 0) != -1)
    fail("zombie pid");
  wait(0);
  if(setpriority(pid, 0) != -1)
    fail("reaped pid");

  // 父进程提到最高优先级 0，保证布置期间不被子进程抢占。
  setpriority(getpid(), 0);
  ordercheck(3, 'B', 'A', 'A', 0, "AB");  // 提升队尾者：立即生效
  ordercheck(1, 'A', 'B', 'A', 3, "BA");  // 降低队首者：立即生效
  ordercheck(3, 'A', 'B', 'A', 3, "AB");  // 同优先级设置：不改变 FIFO 位置
  setpriority(getpid(), 2);

  printf("nicetest: cross PASS\n");
}

int
main(int argc, char **argv)
{
  if(argc == 1){
    check(0, 2);
    check(-1, 1);
    check(2147483647, 3);
    check(-2147483647 - 1, 0);
    printf("nicetest: PASS (2 -> 1 -> 3 -> 0)\n");
    exit(0);
  }

  if(argc == 2 && strcmp(argv[1], "cross") == 0){
    crosstest();
    exit(0);
  }

  int high = argc == 2 && strcmp(argv[1], "high") == 0;
  int low = argc == 2 && strcmp(argv[1], "low") == 0;
  if(!high && !low){
    fprintf(2, "usage: nicetest [high|low|cross]\n");
    exit(1);
  }

  int prio = high ? 1 : 3;
  check(high ? -1 : 1, prio);
  printf("nicetest: pid=%d priority=%d\n", getpid(), prio);
  exit(sleep(1200) < 0);
}