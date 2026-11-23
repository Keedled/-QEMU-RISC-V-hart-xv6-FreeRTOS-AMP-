// mmap + 懒分配 测试。
// 覆盖：懒 sbrk（读为零、写入回读、read() 触发内核代填页）、
// 匿名 mmap、文件 mmap（与 read() 内容一致）、fork 后子进程
// 独立填充、MAP_SHARED 写回（munmap 与 exit 两条路径）。

#include "kernel/types.h"
#include "kernel/fcntl.h"
#include "user/user.h"

#define PGS 4096

static int failed = 0;

static void
ok(const char *name)
{
  printf("%s: OK\n", name);
}

static void
fail(const char *name, const char *why)
{
  printf("%s: FAIL %s\n", name, why);
  failed = 1;
}

// 读整个文件，返回字节数（简单起见文件都很小）。
static int
readfile(int fd, char *buf, int max)
{
  int tot = 0, n;
  while((n = read(fd, buf + tot, max - tot)) > 0)
    tot += n;
  return tot;
}

// 1. 懒 sbrk：只扩大边界不分配内存，访问时才缺页分配。
static void
test_lazy_sbrk(void)
{
  char *p;
  int i;

  p = sbrk(4 * PGS);
  if(p == (char*)-1)
    return fail("lazy sbrk", "sbrk failed");

  // 尚未写过的页读出来必须是零（缺页时分配的零页）。
  for(i = 0; i < 4 * PGS; i += 7){
    if(p[i] != 0)
      return fail("lazy sbrk", "unwritten page not zero");
  }

  // 写入并回读。
  for(i = 0; i < 4 * PGS; i += 3)
    p[i] = (char)(i * 37);

  for(i = 0; i < 4 * PGS; i += 3){
    if(p[i] != (char)(i * 37))
      return fail("lazy sbrk", "write/read mismatch");
  }

  // 缩回去再涨回来：内容不应残留。
  sbrk(-4 * PGS);
  p = sbrk(4 * PGS);
  if(p[0] != 0)
    return fail("lazy sbrk", "page not zero after shrink+grow");

  sbrk(-4 * PGS);
  ok("lazy sbrk");
}

// 2. read() 到懒分配的内存：内核 copyout 路径遇到未映射页
// 应当按需填页，而不是报错。
static void
test_read_into_lazy(void)
{
  int fds[2];
  char *p;
  char msg[] = "hello lazy kernel copyout";

  if(pipe(fds) < 0)
    return fail("read into lazy", "pipe failed");
  if(write(fds[1], msg, sizeof(msg)) != sizeof(msg))
    return fail("read into lazy", "pipe write failed");

  p = sbrk(PGS);
  if(p == (char*)-1)
    return fail("read into lazy", "sbrk failed");

  int n = read(fds[0], p, sizeof(msg));
  if(n != (int)sizeof(msg) || strcmp(p, msg) != 0)
    return fail("read into lazy", "read into unmapped page failed");

  close(fds[0]);
  close(fds[1]);
  sbrk(-PGS);
  ok("read into lazy");
}

// 3. 匿名 mmap：零填充、读写、fork 后子进程独立。
static void
test_anon_mmap(void)
{
  char *p;
  int pid, status;

  p = mmap(0, 2 * PGS, PROT_READ | PROT_WRITE,
           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if(p == 0)
    return fail("anon mmap", "mmap returned 0");

  if(p[0] != 0 || p[PGS + 123] != 0)
    return fail("anon mmap", "not zero-filled");

  p[0] = 42;
  p[PGS + 123] = 99;

  pid = fork();
  if(pid == 0){
    // 子进程缺页时得到自己的全新零页（mmap 页不参与 fork 复制）。
    if(p[0] != 0 || p[PGS + 123] != 0)
      exit(1);
    p[0] = 7;
    if(p[0] != 7)
      exit(1);
    exit(0);
  }
  if(pid < 0 || wait(&status) < 0 || status != 0)
    return fail("anon mmap", "child failed");

  // 子进程的修改不影响父进程。
  if(p[0] != 42 || p[PGS + 123] != 99)
    return fail("anon mmap", "child write leaked to parent");

  if(munmap(p, 2 * PGS) < 0)
    return fail("anon mmap", "munmap failed");
  ok("anon mmap");
}

// 4. 文件 mmap：内容应与 read() 一致，越过文件尾是零。
static void
test_file_mmap(void)
{
  int fd, n;
  char *p;
  static char buf[2 * PGS];

  fd = open("mmaptest", O_RDONLY);
  if(fd < 0)
    return fail("file mmap", "open failed");

  p = mmap(0, 2 * PGS, PROT_READ, MAP_PRIVATE, fd, 0);
  if(p == 0)
    return fail("file mmap", "mmap returned 0");

  n = readfile(fd, buf, sizeof(buf));
  if(n <= 0)
    return fail("file mmap", "read failed");
  if(memcmp(p, buf, n) != 0)
    return fail("file mmap", "mmap content != read content");

  // 文件不足 2 页：越过文件尾、但仍在映射区内的部分应保持为零。
  if(n < 2 * PGS){
    int i;
    for(i = n; i < 2 * PGS; i++)
      if(p[i] != 0)
        return fail("file mmap", "beyond-EOF not zero");
  }

  close(fd);
  if(munmap(p, 2 * PGS) < 0)
    return fail("file mmap", "munmap failed");
  ok("file mmap");
}

// 5. MAP_SHARED 写回：munmap 后和子进程 exit 后，文件都应
// 包含修改。fd 关掉也不影响（VMA 持有自己的引用）。
static void
test_shared_writeback(void)
{
  int fd, i, status, pid;
  char *p;
  const char *name = "mmaptmp";
  static char buf[PGS];

  fd = open(name, O_RDWR | O_CREATE);
  if(fd < 0)
    return fail("shared writeback", "open failed");
  for(i = 0; i < PGS; i++)
    if(write(fd, "A", 1) != 1)
      return fail("shared writeback", "write failed");
  close(fd);

  fd = open(name, O_RDWR);
  p = mmap(0, PGS, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if(p == 0)
    return fail("shared writeback", "mmap returned 0");

  p[0] = 'X';
  p[PGS - 1] = 'Z';
  if(munmap(p, PGS) < 0)
    return fail("shared writeback", "munmap failed");

  fd = open(name, O_RDONLY);
  if(fd < 0 || readfile(fd, buf, PGS) != PGS)
    return fail("shared writeback", "reopen failed");
  close(fd);
  if(buf[0] != 'X' || buf[PGS - 1] != 'Z')
    return fail("shared writeback", "munmap did not write back");

  // 子进程 exit 路径的写回：再映射、fork、修改、直接退出。
  fd = open(name, O_RDWR);
  p = mmap(0, PGS, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if(p == 0)
    return fail("shared writeback", "second mmap failed");

  pid = fork();
  if(pid == 0){
    p[5] = 'C';
    exit(0);          // exit() -> vma_close() 应写回
  }
  if(wait(&status) < 0 || status != 0)
    return fail("shared writeback", "child failed");

  fd = open(name, O_RDONLY);
  if(fd < 0 || readfile(fd, buf, PGS) != PGS)
    return fail("shared writeback", "reopen 2 failed");
  close(fd);
  if(buf[5] != 'C' || buf[0] != 'X' || buf[PGS - 1] != 'Z')
    return fail("shared writeback", "child exit did not write back");

  unlink(name);
  ok("shared writeback");
}

// 6. 大块懒 sbrk 后直接 fork：新区域连页表页都不存在，
// uvmcopy 必须容忍 walk() 返回 0（回归：曾在第二个循环
// 解引用 NULL 导致内核 panic）。
static void
test_lazy_fork(void)
{
  enum { BIG = 4 * 1024 * 1024 };   // 4MB，跨过 2MB 的 L2 页表边界
  char *p;
  int pid, status;

  p = sbrk(BIG);
  if(p == (char*)-1)
    return fail("lazy fork", "sbrk failed");

  // 不触碰任何新页，直接 fork：子进程地址空间大部分是“洞”。
  pid = fork();
  if(pid == 0){
    // 子进程只按需填充首尾两页。
    p[0] = 1;
    p[BIG - 1] = 2;
    if(p[0] != 1 || p[BIG - 1] != 2)
      exit(1);
    exit(0);
  }
  if(pid < 0 || wait(&status) < 0 || status != 0)
    return fail("lazy fork", "child failed");

  // 父进程缺页得到自己的零页，不受子进程写入影响。
  if(p[0] != 0 || p[BIG - 1] != 0)
    return fail("lazy fork", "child write leaked");
  p[0] = 3;
  if(p[0] != 3)
    return fail("lazy fork", "parent write failed");

  sbrk(-BIG);
  ok("lazy fork");
}

// 7. 栈保护页：访问必须杀死进程，而不是 panic 内核
//（回归：vmfaultin 曾把保护页当懒分配洞重映射，触发
// mappages: remap panic）。
static void
test_guard(void)
{
  int pid, status, fds[2];
  // exec 后布局：[代码/数据/堆][保护页][栈]，sz 页对齐，
  // 保护页就在 sz - 2 页处。
  char *guard = (char*)sbrk(0) - 2 * PGS;

  // 内核代访问（copyout）保护页：read 拿不到数据，但内核必须安然无恙。
  // 注意 piperead 在 copyout 失败时返回已拷贝字节数 0，而非 -1。
  if(pipe(fds) < 0)
    return fail("guard", "pipe failed");
  if(write(fds[1], "g", 1) != 1)
    return fail("guard", "pipe write failed");
  if(read(fds[0], guard, 1) == 1)
    return fail("guard", "read into guard should not deliver data");
  close(fds[0]);
  close(fds[1]);

  // 用户态直接写保护页：子进程应被杀死，父进程与内核无恙。
  pid = fork();
  if(pid == 0){
    *(volatile char*)guard = 1;
    exit(0);    // 不应执行到这里
  }
  if(pid < 0 || wait(&status) < 0 || status == 0)
    return fail("guard", "child should have been killed");
  ok("guard");
}

int
main(void)
{
  test_lazy_sbrk();
  test_read_into_lazy();
  test_anon_mmap();
  test_file_mmap();
  test_shared_writeback();
  test_lazy_fork();
  test_guard();

  if(failed){
    printf("SOME TESTS FAILED\n");
    exit(1);
  }
  printf("ALL TESTS PASSED\n");
  exit(0);
}
