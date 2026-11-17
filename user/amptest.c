#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define ROUNDS  100
#define WORKERS 4

static int
run_requests(int worker)
{
  for (int i = 0; i < ROUNDS; i++) {
    // 每个进程、每一轮使用不同数据；避开故障注入的 123 + 456。
    int a = worker * 10000 + i;
    int b = 100000 + i * 7;
    int expected = a + b;
    int actual = amp_add(a, b);

    if (actual != expected) {
      printf("FAIL worker=%d round=%d a=%d b=%d got=%d want=%d\n",
             worker, i, a, b, actual, expected);
      return 1;
    }
  }
  return 0;
}

int
main(void)
{
  printf("amptest: sequential, %d requests\n", ROUNDS);

  if (run_requests(0) != 0)
    exit(1);

  printf("sequential: PASS\n");
  printf("amptest: %d workers, %d requests each\n",
         WORKERS, ROUNDS);

  int started = 0;
  int failed = 0;

  for (int i = 0; i < WORKERS; i++) {
    int pid = fork();

    if (pid < 0) {
      printf("FAIL: fork worker=%d\n", i + 1);
      failed = 1;
      break;
    }

    if (pid == 0)
      exit(run_requests(i + 1));

    started++;
  }

  // 即使部分 fork 失败，也回收已经启动的子进程。
  for (int i = 0; i < started; i++) {
    int status = -1;
    int pid = wait(&status);

    if (pid < 0 || status != 0) {
      printf("FAIL: child pid=%d status=%d\n", pid, status);
      failed = 1;
    }
  }

  if (failed)
    exit(1);

  printf("concurrent: PASS\n");
  printf("amptest: PASS, %d requests verified\n",
         ROUNDS * (1 + WORKERS));
  exit(0);
}