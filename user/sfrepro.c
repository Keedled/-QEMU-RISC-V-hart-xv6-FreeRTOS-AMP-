// 完整复刻 usertests sbrkbasic
#include "kernel/types.h"
#include "user/user.h"

void
sbrkbasic(char *s)
{
  enum { TOOMUCH=1024*1024*1024};
  int i, pid, xstatus;
  char *c, *a, *b;

  // does sbrk() return the expected failure value?
  pid = fork();
  if(pid < 0){
    printf("fork failed in sbrkbasic\n");
    exit(1);
  }
  if(pid == 0){
    printf("inner child: pid=%d\n", getpid());
    a = sbrk(TOOMUCH);
    if(a == (char*)0xffffffffffffffffL){
      // it's OK if this fails.
      printf("inner child: sbrk failed, exit(0)\n");
      exit(0);
    }
    printf("inner child: sbrk(1GB) ok a=%p\n", a);

    for(b = a; b < a+TOOMUCH; b += 4096){
      *b = 99;
    }

    printf("inner child: allocate a lot of memory succeeded!\n");
    exit(1);
  }

  wait(&xstatus);
  printf("parent: inner child xstatus=%d\n", xstatus);
  if(xstatus == 1){
    printf("%s: too much memory allocated!\n", s);
    exit(1);
  }

  // can one sbrk() less than a page?
  a = sbrk(0);
  for(i = 0; i < 5000; i++){
    b = sbrk(1);
    if(b != a){
      printf("%s: sbrk test failed %d %x %x\n", s, i, a, b);
      exit(1);
    }
    *b = 1;
    a = b + 1;
  }
  pid = fork();
  if(pid < 0){
    printf("%s: sbrk test fork failed\n", s);
    exit(1);
  }
  c = sbrk(1);
  c = sbrk(1);
  if(c != a + 1){
    printf("%s: sbrk test failed post-fork\n", s);
    exit(1);
  }
  if(pid == 0)
    exit(0);
  wait(&xstatus);
  printf("parent: final wait xstatus=%d\n", xstatus);
  exit(xstatus);
}

int
main(void)
{
  int pid, xstatus;

  pid = fork();
  if(pid == 0){
    sbrkbasic("sbrkbasic");
    exit(0);
  }
  wait(&xstatus);
  printf("run: xstatus=%d\n", xstatus);
  exit(0);
}
