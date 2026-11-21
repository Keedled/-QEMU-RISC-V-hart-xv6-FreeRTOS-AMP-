#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

// 用法: setprio <pid> <prio>
// 把指定进程的调度优先级设为 prio（0 最高，3 最低，越界自动 clamp）。
// 配合后台运行的 nicetest high/low 等长命进程做交互实验。
int
main(int argc, char **argv)
{
  if(argc != 3){
    fprintf(2, "usage: setprio pid prio\n");
    exit(1);
  }
  int r = setpriority(atoi(argv[1]), atoi(argv[2]));
  if(r < 0){
    fprintf(2, "setprio: no such process\n");
    exit(1);
  }
  printf("pid %s priority = %d\n", argv[1], r);
  exit(0);
}