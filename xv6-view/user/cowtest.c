#include "kernel/types.h"
#include "kernel/riscv.h"
#include "user/user.h"

static void
bigfork(void)
{
  const int size = 80 * 1024 * 1024;
  const int last = size - PGSIZE;
  int status;
  volatile char *p = sbrk(size);

  if(p == (char *)-1){
    fprintf(2, "bigfork: sbrk(80 MiB) failed\n");
    exit(1);
  }

  for(int i = 0; i < size; i += PGSIZE)
    p[i] = 'A';

  int pid = fork();
  if(pid < 0){
    fprintf(2, "bigfork: fork failed after allocating 80 MiB\n");
    exit(1);
  }
  if(pid == 0){
    if(p[last] != 'A')
      exit(2);
    p[last] = 'B';
    exit(p[last] == 'B' ? 0 : 3);
  }

  if(wait(&status) != pid || status != 0 || p[last] != 'A'){
    fprintf(2, "bigfork: child failed or parent data changed\n");
    exit(1);
  }

  if(sbrk(-size) == (char *)-1){
    fprintf(2, "bigfork: sbrk shrink failed\n");
    exit(1);
  }
  printf("cowtest: 80 MiB fork PASS\n");
}

int
main(void)
{
  int fd[2], status;
  volatile char *p = sbrk(2 * PGSIZE);

  if(p == (char *)-1 || pipe(fd) < 0){
    fprintf(2, "cowtest: setup failed\n");
    exit(1);
  }
  p[0] = 'A';
  p[PGSIZE] = 'B';

  int pid = fork();
  if(pid < 0){
    fprintf(2, "cowtest: fork failed\n");
    exit(1);
  }
  if(pid == 0){
    close(fd[1]);
    p[0] = 'X';
    if(p[0] != 'X')
      exit(2);
    if(read(fd[0], (void *)(p + PGSIZE), 1) != 1 || p[PGSIZE] != 'Y')
      exit(3);
    close(fd[0]);
    exit(0);
  }

  close(fd[0]);
  int n = write(fd[1], "Y", 1);
  close(fd[1]);
  if(wait(&status) != pid || status != 0 || n != 1){
    fprintf(2, "cowtest: child failed (2=store, 3=read/copyout)\n");
    exit(1);
  }
  if(p[0] != 'A' || p[PGSIZE] != 'B'){
    fprintf(2, "cowtest: child write changed parent memory\n");
    exit(1);
  }
  printf("cowtest: store and copyout PASS\n");
  
  bigfork();
  bigfork();

  exit(0);
}

