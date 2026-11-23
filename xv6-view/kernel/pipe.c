#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"

#define PIPESIZE 512

struct pipe {
  struct spinlock lock;
  char data[PIPESIZE];
  uint nread;     // number of bytes read
  uint nwrite;    // number of bytes written
  int readopen;   // read fd is still open
  int writeopen;  // write fd is still open
};

struct pipe_slab {
  struct pipe_slab *prev, *next;
  uint used;
  struct pipe slots[];
};

enum { 
    PIPE_SLOTS = (PGSIZE - sizeof(struct pipe_slab)) / sizeof(struct pipe) 
};
_Static_assert(PIPE_SLOTS > 1 && PIPE_SLOTS < 32, "pipe slab capacity");

#define PIPE_FULL ((1U << PIPE_SLOTS) - 1)

static struct {
  struct spinlock lock;
  struct pipe_slab *partial;
} pipe_cache;


static void
pipe_slab_link(struct pipe_slab *s)
{
  s->prev = 0;
  s->next = pipe_cache.partial;
  if(s->next)
    s->next->prev = s;
  pipe_cache.partial = s;
}

static void
pipe_slab_unlink(struct pipe_slab *s)
{
  if(s->prev)
    s->prev->next = s->next;
  else
    pipe_cache.partial = s->next;
  if(s->next)
    s->next->prev = s->prev;
}

static struct pipe *
pipe_slab_alloc(void)
{
  acquire(&pipe_cache.lock);
  struct pipe_slab *s = pipe_cache.partial;
  if(s == 0){
    s = kalloc_order(0);
    if(s == 0){
      release(&pipe_cache.lock);
      return 0;
    }
    s->used = 0;
    pipe_slab_link(s);
  }

  uint i = 0;
  while(s->used & (1U << i))
    i++;
  s->used |= 1U << i;
  if(s->used == PIPE_FULL)
    pipe_slab_unlink(s);
  release(&pipe_cache.lock);
  return &s->slots[i];
}

static void
pipe_slab_free(struct pipe *pi)
{
  struct pipe_slab *s = (struct pipe_slab *)PGROUNDDOWN((uint64)pi);
  uint64 offset = (uint64)pi - (uint64)&s->slots[0];
  if(offset % sizeof(*pi) != 0 || offset / sizeof(*pi) >= PIPE_SLOTS)
    panic("pipe slab: bad slot");
  uint bit = 1U << (offset / sizeof(*pi));

  acquire(&pipe_cache.lock);
  if((s->used & bit) == 0)
    panic("pipe slab: free slot");
  int was_full = s->used == PIPE_FULL;
  s->used &= ~bit;
  if(s->used == 0){
    pipe_slab_unlink(s);
    release(&pipe_cache.lock);
    kfree_order(s, 0);
    return;
  }
  if(was_full)
    pipe_slab_link(s);
  release(&pipe_cache.lock);
}

#define PIPE_SLAB_SELFTEST  // Enable for one boot to test slot and page reuse.
#ifdef PIPE_SLAB_SELFTEST
static void
pipe_slab_selftest(void)
{
  struct pipe *first[PIPE_SLOTS];
  for(int i = 0; i < PIPE_SLOTS; i++){
    first[i] = pipe_slab_alloc();
    if(first[i] == 0 || (i > 0 && first[i] != first[0] + i))
      panic("pipe slab test: pack");
  }
  struct pipe *extra = pipe_slab_alloc();
  if(extra == 0 || PGROUNDDOWN((uint64)extra) == PGROUNDDOWN((uint64)first[0]))
    panic("pipe slab test: grow");

  pipe_slab_free(first[0]);
  struct pipe *reused = pipe_slab_alloc();
  if(reused != first[0])
    panic("pipe slab test: reuse");
  first[0] = reused;
  for(int i = 0; i < PIPE_SLOTS; i++)
    pipe_slab_free(first[i]);
  pipe_slab_free(extra);
  if(pipe_cache.partial != 0)
    panic("pipe slab test: drain");
  printf("pipe slab: PASS (%d objects per page)\n", PIPE_SLOTS);
}
#endif

void
pipeinit(void)
{
  initlock(&pipe_cache.lock, "pipe_cache");
  pipe_cache.partial = 0;
#ifdef PIPE_SLAB_SELFTEST
  pipe_slab_selftest();
#endif
}

int
pipealloc(struct file **f0, struct file **f1)
{
  struct pipe *pi;

  pi = 0;
  *f0 = *f1 = 0;
  if((*f0 = filealloc()) == 0 || (*f1 = filealloc()) == 0)
    goto bad;
  if((pi = pipe_slab_alloc()) == 0)
    goto bad;
  pi->readopen = 1;
  pi->writeopen = 1;
  pi->nwrite = 0;
  pi->nread = 0;
  initlock(&pi->lock, "pipe");
  (*f0)->type = FD_PIPE;
  (*f0)->readable = 1;
  (*f0)->writable = 0;
  (*f0)->pipe = pi;
  (*f1)->type = FD_PIPE;
  (*f1)->readable = 0;
  (*f1)->writable = 1;
  (*f1)->pipe = pi;
  return 0;

 bad:
  if(pi)
    pipe_slab_free(pi);
  if(*f0)
    fileclose(*f0);
  if(*f1)
    fileclose(*f1);
  return -1;
}

void
pipeclose(struct pipe *pi, int writable)
{
  acquire(&pi->lock);
  if(writable){
    pi->writeopen = 0;
    wakeup(&pi->nread);
  } else {
    pi->readopen = 0;
    wakeup(&pi->nwrite);
  }
  if(pi->readopen == 0 && pi->writeopen == 0){
    release(&pi->lock);
    pipe_slab_free(pi);
  } else
    release(&pi->lock);
}

int
pipewrite(struct pipe *pi, uint64 addr, int n)
{
  int i = 0;
  struct proc *pr = myproc();

  acquire(&pi->lock);
  while(i < n){
    if(pi->readopen == 0 || pr->killed){
      release(&pi->lock);
      return -1;
    }
    if(pi->nwrite == pi->nread + PIPESIZE){ //DOC: pipewrite-full
      wakeup(&pi->nread);
      sleep(&pi->nwrite, &pi->lock);
    } else {
      char ch;
      if(copyin(pr->pagetable, &ch, addr + i, 1) == -1)
        break;
      pi->data[pi->nwrite++ % PIPESIZE] = ch;
      i++;
    }
  }
  wakeup(&pi->nread);
  release(&pi->lock);

  return i;
}

int
piperead(struct pipe *pi, uint64 addr, int n)
{
  int i;
  struct proc *pr = myproc();
  char ch;

  acquire(&pi->lock);
  while(pi->nread == pi->nwrite && pi->writeopen){  //DOC: pipe-empty
    if(pr->killed){
      release(&pi->lock);
      return -1;
    }
    sleep(&pi->nread, &pi->lock); //DOC: piperead-sleep
  }
  for(i = 0; i < n; i++){  //DOC: piperead-copy
    if(pi->nread == pi->nwrite)
      break;
    ch = pi->data[pi->nread++ % PIPESIZE];
    if(copyout(pr->pagetable, addr + i, &ch, 1) == -1)
      break;
  }
  wakeup(&pi->nwrite);  //DOC: piperead-wakeup
  release(&pi->lock);
  return i;
}
