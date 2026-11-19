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

  int high = argc == 2 && strcmp(argv[1], "high") == 0;
  int low = argc == 2 && strcmp(argv[1], "low") == 0;
  if(!high && !low){
    fprintf(2, "usage: nicetest [high|low]\n");
    exit(1);
  }

  int prio = high ? 1 : 3;
  check(high ? -1 : 1, prio);
  printf("nicetest: pid=%d priority=%d\n", getpid(), prio);
  exit(sleep(1200) < 0);
}