// XV6 physical page allocator. All orders count powers of 4 KiB pages.
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

extern char end[];

enum {
  BUDDY_MAX_ORDER = 15,  // 128 MiB with 4 KiB pages.
  NPAGES = (PHYSTOP - KERNBASE) / PGSIZE,
};

_Static_assert(KERNBASE % ((1UL << BUDDY_MAX_ORDER) * PGSIZE) == 0,
               "KERNBASE must align to the largest block");
_Static_assert(PHYSTOP % PGSIZE == 0, "PHYSTOP must be page aligned");

struct run {
  struct run *prev;
  struct run *next;
};

static struct {
  struct spinlock lock;
  uint first;
  struct run *free[BUDDY_MAX_ORDER + 1];
  // At a block head: +(order+1) free, -(order+1) allocated.
  // Zero marks every other page, including reserved pages.
  signed char tag[NPAGES];
} buddy;

static void buddy_selftest(void);

static uint
pfn(uint64 pa)
{
  return (pa - KERNBASE) / PGSIZE;
}

static struct run *
block_at(uint index)
{
  return (struct run *)(KERNBASE + (uint64)index * PGSIZE);
}

// During kinit there are no concurrent callers. Later, hold buddy.lock.
static void
push_block(uint index, int order)
{
  struct run *r = block_at(index);
  r->prev = 0;
  r->next = buddy.free[order];
  if(r->next != 0)
    r->next->prev = r;
  buddy.free[order] = r;
  buddy.tag[index] = order + 1;
}

static void
remove_block(uint index, int order)
{
  struct run *r = block_at(index);
  if(r->prev != 0)
    r->prev->next = r->next;
  else
    buddy.free[order] = r->next;
  if(r->next != 0)
    r->next->prev = r->prev;
  buddy.tag[index] = 0;
}

void
kinit(void)
{
  uint64 first = PGROUNDUP((uint64)end);
  if(first < KERNBASE || first >= PHYSTOP)
    panic("buddy: kinit range");
  initlock(&buddy.lock, "buddy");
  buddy.first = pfn(first);

  // Tile only [roundup(end), PHYSTOP) with aligned blocks.
  for(uint index = buddy.first; index < NPAGES;){
    int order = BUDDY_MAX_ORDER;
    uint n = 1U << order;
    while((index & (n - 1)) != 0 || n > NPAGES - index){
      order--;
      n >>= 1;
    }
    push_block(index, order);
    index += n;
  }
  buddy_selftest();
}

// Return a naturally aligned block of 2^order contiguous pages, or 0.
void *
kalloc_order(int order)
{
  if(order < 0 || order > BUDDY_MAX_ORDER)
    return 0;

  acquire(&buddy.lock);
  int found = order;
  while(found <= BUDDY_MAX_ORDER && buddy.free[found] == 0)
    found++;
  if(found > BUDDY_MAX_ORDER){
    release(&buddy.lock);
    return 0;
  }

  struct run *r = buddy.free[found];
  uint index = pfn((uint64)r);
  remove_block(index, found);
  while(found > order){
    found--;
    // Keep the lower half for the request and return the upper half.
    push_block(index + (1U << found), found);
  }
  buddy.tag[index] = -(order + 1);
  release(&buddy.lock);

  if(order == 0)
    memset(r, 5, PGSIZE);
  return r;
}

// Release the original block head with the same order used to allocate it.
void
kfree_order(void *pa, int order)
{
  uint64 addr = (uint64)pa;
  if(order < 0 || order > BUDDY_MAX_ORDER || addr % PGSIZE != 0 ||
     addr < KERNBASE || addr >= PHYSTOP)
    panic("buddy: kfree address/order");
  uint index = pfn(addr);
  if(index < buddy.first)
    panic("buddy: kfree reserved");

  acquire(&buddy.lock);
  if(buddy.tag[index] != -(order + 1))
    panic("buddy: kfree block/order");
  if(order == 0)
    memset(pa, 1, PGSIZE);
  buddy.tag[index] = 0;

  while(order < BUDDY_MAX_ORDER){
    uint other = index ^ (1U << order);
    if(other < buddy.first || other >= NPAGES ||
       buddy.tag[other] != order + 1)
      break;
    remove_block(other, order);
    if(other < index)
      index = other;
    order++;
  }
  push_block(index, order);
  release(&buddy.lock);
}

void *
kalloc(void)
{
  return kalloc_order(0);
}

void
kfree(void *pa)
{
  kfree_order(pa, 0);
}


static void
buddy_selftest(void)
{
  // 当前 128 MiB 布局下，启动时能拿到一个 64 MiB 块。
  void *whole = kalloc_order(14);
  if(whole == 0)
    panic("buddy test: no order 14");

  // 暂时拿走可能已经空闲的另一个 32 MiB 块，确保后面必须拆分 whole。
  void *spare = kalloc_order(13);
  kfree_order(whole, 14);

  void *a = kalloc_order(13);
  void *b = kalloc_order(13);
  if(a != whole || (uint64)b != (uint64)whole + (1UL << 13) * PGSIZE)
    panic("buddy test: split");

  kfree_order(a, 13);
  if(kalloc_order(14) != 0)
    panic("buddy test: premature merge");

  kfree_order(b, 13);
  void *merged = kalloc_order(14);
  if(merged != whole)
    panic("buddy test: merge");

  kfree_order(merged, 14);
  if(spare != 0)
    kfree_order(spare, 13);

  printf("buddy: split/merge PASS\n");
}