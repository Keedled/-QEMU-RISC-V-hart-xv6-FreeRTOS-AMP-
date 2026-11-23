// XV6 physical page allocator. All orders count powers of 4 KiB pages.
// 基于伙伴(Buddy)算法的物理页分配器:
//   - 管理 [KERNBASE, PHYSTOP) 共 128 MiB 物理内存(内核镜像 end 之前的部分保留);
//   - 以 2^order 个连续页为"块"进行分配/释放,order 取值 [0, BUDDY_MAX_ORDER];
//   - 分配时若只有更大的块则逐级对半"分裂",释放时与同阶空闲伙伴逐级"合并",
//     从而支持连续多页分配并有效抑制外部碎片。
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

extern char end[];

enum {
  BUDDY_MAX_ORDER = 15,  // 128 MiB with 4 KiB pages.
                         // 最大块阶数:2^15 页 * 4 KiB = 128 MiB,即整个可管理内存
  NPAGES = (PHYSTOP - KERNBASE) / PGSIZE,  // 可管理的总页数(32768 页)
};

// 编译期检查伙伴算法成立的前提:
// 1) KERNBASE 必须对齐到最大块边界,保证"页索引异或求伙伴"的自然对齐性质;
// 2) PHYSTOP 必须页对齐,保证内存范围恰好由整数个页组成。
_Static_assert(KERNBASE % ((1UL << BUDDY_MAX_ORDER) * PGSIZE) == 0,
               "KERNBASE must align to the largest block");
_Static_assert(PHYSTOP % PGSIZE == 0, "PHYSTOP must be page aligned");

// 空闲链表节点:直接内嵌在每个空闲块的首页中(空闲内存本身存指针,零额外空间开销)。
// 采用双向链表,使释放时摘除任意伙伴块(remove_block)为 O(1)。
struct run {
  struct run *prev;
  struct run *next;
};

static struct {
  struct spinlock lock;             // 保护整个分配器的自旋锁,支持多核并发
  uint first;                       // end 之后第一个可管理页的索引,之前的页属于内核镜像保留区
  struct run *free[BUDDY_MAX_ORDER + 1];  // 按阶分级的 16 条空闲链表:free[k] 挂所有 2^k 页的空闲块
  // At a block head: +(order+1) free, -(order+1) allocated.
  // Zero marks every other page, including reserved pages.
  // tag 的编码:一个字节同时表达"状态 + 阶数":
  //   +(order+1):该块空闲,且恰好完整地挂在 free[order] 链表中;
  //   -(order+1):该块已分配,阶数为 order;
  //   0:非块首页,或保留页(内核镜像区)。
  // 用符号编码状态、绝对值编码阶数,释放时无需任何额外查找。
  signed char tag[NPAGES];
  uint refs[NPAGES];  // Protected by buddy.lock.
} buddy;

static void buddy_selftest(void);

// 物理地址 -> 页索引(相对 KERNBASE)
static uint
pfn(uint64 pa)
{
  return (pa - KERNBASE) / PGSIZE;
}

// 页索引 -> 该页的内核虚拟地址(内核直映射区,物理地址 + KERNBASE 即可访问)
static struct run *
block_at(uint index)
{
  return (struct run *)(KERNBASE + (uint64)index * PGSIZE);
}

// During kinit there are no concurrent callers. Later, hold buddy.lock.
// 把 [index, index + 2^order) 这个块头插进 free[order] 链表,并标记为"空闲"。
// kinit 阶段无并发,可不加锁;其余路径调用前必须持有 buddy.lock。
static void
push_block(uint index, int order)
{
  struct run *r = block_at(index);
  r->prev = 0;
  r->next = buddy.free[order];
  if(r->next != 0)
    r->next->prev = r;
  buddy.free[order] = r;
  buddy.tag[index] = order + 1;   // 正数标记:空闲,阶数 order
}

// 从 free[order] 链表中 O(1) 摘除指定块(双向链表可直接定位前后节点)。
// 调用前必须持有 buddy.lock。
static void
remove_block(uint index, int order)
{
  struct run *r = block_at(index);
  if(r->prev != 0)
    r->prev->next = r->next;
  else
    buddy.free[order] = r->next;  // 摘的是链表头
  if(r->next != 0)
    r->next->prev = r->prev;
  buddy.tag[index] = 0;
}

// 初始化:把 [roundup(end), PHYSTOP) 的空闲内存铺成若干个自然对齐的最大块。
// 内核在物理地址空间的分布于 [KERNBASE, end) 区间内。
void
kinit(void)
{
  /*
  * 由于内核在物理地址中的布局是[kerne_base,end),因此我们的可以地址空间是[end,PYHSTOP] 
  * 如果 end 已经是 0x80001000：说明这页内存的开头刚好是内核的结束位置，这页及以后的页都是空闲的。
  * 所以空闲内存的起点 first 就应该是 0x80001000，不应该跳过这页浪费它。
  * 如果 end 是 0x80001001：说明这页内存已经被内核占用了 1 个字节，绝对不能分配给别人。
  * 此时 0x80001001 + 0xFFF = 0x80002000，正好进位到了下一页，这就是为什么哪怕多出 1 个字节，也能恰好顶到下一个页边界。
  */
  uint64 first = PGROUNDUP((uint64)end);  
  if(first < KERNBASE || first >= PHYSTOP)
    panic("buddy: kinit range");
  initlock(&buddy.lock, "buddy");
  buddy.first = pfn(first);

  // Tile only [roundup(end), PHYSTOP) with aligned blocks.
  // "铺砖"式初始化:每个位置贪心地选最大的、既自然对齐又不越界的块。
  for(uint index = buddy.first; index < NPAGES;){
    int order = BUDDY_MAX_ORDER;
    uint n = 1U << order;
    // (index & (n-1)) == 0 保证块首页索引是 2^order 的倍数(自然对齐),
    // 这是伙伴异或运算成立的前提;n > NPAGES - index 则防止块越过 PHYSTOP。
    while((index & (n - 1)) != 0 || n > NPAGES - index){
      order--;
      n >>= 1;
    }
    push_block(index, order);
    index += n;
  }
  buddy_selftest();  // 启动时验证分裂/合并逻辑正确
}

// Return a naturally aligned block of 2^order contiguous pages, or 0.
// 分配一个自然对齐的 2^order 连续页块,失败返回 0。
void *
kalloc_order(int order)
{
  if(order < 0 || order > BUDDY_MAX_ORDER)
    return 0;

  acquire(&buddy.lock);
  // 第一步:从请求的阶数向上找第一个非空的空闲链表(最小可用块)。
  int found = order;
  while(found <= BUDDY_MAX_ORDER && buddy.free[found] == 0)
    found++;
  if(found > BUDDY_MAX_ORDER){
    release(&buddy.lock);
    return 0;   // 没有任何足够大的块,分配失败
  }

  struct run *r = buddy.free[found];
  uint index = pfn((uint64)r);
  remove_block(index, found);
  // 第二步:逐级对半分裂,直到恰好等于请求的阶数。
  while(found > order){
    found--;
    // Keep the lower half for the request and return the upper half.
    // 保留低半部分继续服务请求,把高半部分挂回低一阶的空闲链表。
    // 保留低半使返回地址就是原块首,地址稳定。
    push_block(index + (1U << found), found);
  }
  buddy.tag[index] = -(order + 1);  // 负数标记:已分配,阶数 order
  if(order == 0)buddy.refs[index] = 1;
  release(&buddy.lock);

  // 单页分配沿用 xv6 传统:填垃圾值,让"使用未初始化内存"的 bug 尽早暴露。
  if(order == 0)
    memset(r, 5, PGSIZE);
  return r;
}

void
kaddref(void *pa)
{
  uint64 addr = (uint64)pa;
  if((addr % PGSIZE) != 0 || addr < KERNBASE || addr >= PHYSTOP)
    panic("kaddref: bad address");

  int index = pfn(addr);
  acquire(&buddy.lock);
  if(index < buddy.first || buddy.tag[index] != -1 ||
     buddy.refs[index] == 0 || buddy.refs[index] == ~0U)
    panic("kaddref: invalid page");
  buddy.refs[index]++;
  release(&buddy.lock);
}

// Release the original block head with the same order used to allocate it.
// 释放块:pa 必须是分配时返回的块首地址,order 必须与分配时一致,否则 panic。
void
kfree_order(void *pa, int order)
{
  uint64 addr = (uint64)pa;
  // 严格校验:阶数合法、地址页对齐、在可管理范围内。
  if(order < 0 || order > BUDDY_MAX_ORDER || addr % PGSIZE != 0 ||
     addr < KERNBASE || addr >= PHYSTOP)
    panic("buddy: kfree address/order");
  uint index = pfn(addr);
  if(index < buddy.first)
    panic("buddy: kfree reserved");  // 不能释放内核镜像保留区

  acquire(&buddy.lock);
  if(buddy.tag[index] != -(order + 1))
    panic("buddy: kfree block/order");  // 抓重复释放 / 阶数不匹配 / 非块首地址
  if(order == 0){
    if(buddy.refs[index] == 0)
      panic("kfree_order: zero refcount");
    
    if(--buddy.refs[index] != 0){     //来自COW的虚假释放，引用数 != 0 说明它还在使用，因此把锁还回去就行，不需要真的还给伙伴系统。
      release(&buddy.lock);
      return;
    }
    memset(pa, 1, PGSIZE);
  }
  buddy.tag[index] = 0;

  // 伙伴合并:自然对齐的 2^order 块,其伙伴页索引 = index ^ (1 << order),
  // 即翻转第 order 位。仅当伙伴"空闲且恰好是同阶完整块"(tag == order+1)时才合并;
  // 若伙伴已被分裂或已分配,其首页 tag 是别的值,天然阻止错误合并。
  while(order < BUDDY_MAX_ORDER){
    uint other = index ^ (1U << order);
    if(other < buddy.first || other >= NPAGES ||
       buddy.tag[other] != order + 1)
      break;   // 伙伴在保留区 / 越界 / 不是同阶空闲块 -> 停止合并
    remove_block(other, order);
    if(other < index)
      index = other;   // 合并后的块首取两者中较低的地址
    order++;
  }
  push_block(index, order);  // 把最终(可能已合并成大块)的块挂回空闲链表
  release(&buddy.lock);
}

// 启动自检:验证分裂地址正确、不会过早合并、递归合并能还原大块。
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