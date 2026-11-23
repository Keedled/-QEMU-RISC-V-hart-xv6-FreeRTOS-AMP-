//
// vma.c —— mmap 与懒分配(lazy allocation)的 VMA 管理。
//
// 设计要点：
//   * mmap() 只登记一个 VMA（虚拟内存区域），不分配任何物理页。
//   * 用户第一次访问该区域时触发缺页异常（scause 12/13/15），
//     usertrap() 调用 vmfaultin()：匿名映射填零页；文件映射
//     用 readi() 从文件读入对应内容。
//   * 映射区放在 TRAPFRAME 正下方，自顶向下分配，与堆区(p->sz 以下)不重叠。
//   * munmap()/exit()/exec() 负责回收：MAP_SHARED 的脏页（PTE_D）
//     用 writei() 写回文件，然后解除映射并释放物理页。
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"

static struct vmarea *vma_find(struct proc *p, uint64 va);
static int vma_fill(struct proc *p, struct vmarea *v, uint64 va0);

// 分配一个新的映射区：登记 VMA 并返回起始虚拟地址，失败返回 0。
// addr 参数（用户传的第一个参数）被忽略，地址由内核自顶向下选择。
uint64
vma_alloc(struct proc *p, uint64 len, int prot, int flags,
          struct file *f, uint64 offset)
{
  if(len == 0)
    return 0;
  uint64 alen = PGROUNDUP(len);
  if(alen < len)
    return 0;                       // len 过大，页对齐后溢出

  struct vmarea *v = 0;
  for(int i = 0; i < NVMA; i++){
    if(!p->vma[i].valid){
      v = &p->vma[i];
      break;
    }
  }
  if(v == 0)
    return 0;                       // VMA 表已满

  // 与堆区冲突（或长度溢出）则拒绝。
  if(p->mmap_top < alen || p->mmap_top - alen <= p->sz)
    return 0;

  v->addr = p->mmap_top - alen;
  v->len = alen;
  v->prot = prot;
  v->flags = flags;
  v->offset = offset;
  v->f = f ? filedup(f) : 0;        // VMA 持有自己的文件引用
  v->valid = 1;

  p->mmap_top = v->addr;            // 自顶向下：下次从更低处分配
  return v->addr;
}

// 返回当前 mmap 区的最低地址（没有映射时为 TRAPFRAME）。
// growproc() 用它防止懒分配的堆越界侵入 mmap 区。
uint64
vma_floor(struct proc *p)
{
  uint64 floor = TRAPFRAME;
  for(int i = 0; i < NVMA; i++){
    if(p->vma[i].valid && p->vma[i].addr < floor)
      floor = p->vma[i].addr;
  }
  return floor;
}

// 找到覆盖虚拟地址 va 的 VMA。
static struct vmarea *
vma_find(struct proc *p, uint64 va)
{
  for(int i = 0; i < NVMA; i++){
    struct vmarea *v = &p->vma[i];
    if(v->valid && va >= v->addr && va < v->addr + v->len)
      return v;
  }
  return 0;
}

// 按需建立 va0 处的一页映射（懒分配的核心）。
// 页已映射时返回 -1（此时缺页说明是权限问题，应当杀进程）。
static int
vma_fill(struct proc *p, struct vmarea *v, uint64 va0)
{
  if(va0 < v->addr || va0 >= v->addr + v->len)
    return -1;
  if(walkaddr(p->pagetable, va0) != 0)
    return -1;                      // 已映射

  char *mem = kalloc_order(0);
  if(mem == 0)
    return -1;                      // 内存不足
  memset(mem, 0, PGSIZE);

  int perm = PTE_U | PTE_R;
  if(v->prot & PROT_WRITE)
    perm |= PTE_W;

  // 文件映射：把文件 [offset + (va0-addr), ...) 的内容读进这一页。
  // 文件比映射区短时，多余部分保持为零（kalloc 的页已清零）。
  // 注意先在内核地址上读完再映射：只读映射没有 PTE_W，
  // 经由 readi(user_dst=1)/copyout 写会被当成 COW 页而失败。
  if(!(v->flags & MAP_ANONYMOUS) && v->f && v->f->ip){
    uint64 fileoff = v->offset + (va0 - v->addr);
    uint n = PGSIZE;
    if((uint64)n > v->addr + v->len - va0)
      n = v->addr + v->len - va0;
    if(v->f->ip->size > fileoff){
      ilock(v->f->ip);
      if((uint64)n > v->f->ip->size - fileoff)
        n = v->f->ip->size - fileoff;
      readi(v->f->ip, 0, (uint64)mem, (uint)fileoff, n);
      iunlock(v->f->ip);
    }
  }

  if(mappages(p->pagetable, va0, PGSIZE, (uint64)mem, perm) != 0){
    kfree_order(mem, 0);
    return -1;
  }
  return 0;
}

// 缺页入口（由 usertrap() 和 copyin/copyout 调用）：
//   1. 先看 va 是否落在某个 mmap 区 —— 是则按 VMA 填充该页；
//   2. 否则若 va < sz（sbrk 懒分配的堆区）—— 分配一个零页；
//   3. 都不是则返回 -1（非法地址，调用者负责杀进程）。
int
vmfaultin(struct proc *p, uint64 va)
{
  if(va >= MAXVA)
    return -1;
  uint64 va0 = PGROUNDDOWN(va);

  struct vmarea *v = vma_find(p, va0);
  if(v)
    return vma_fill(p, v, va0);

  if(va0 < PGROUNDUP(p->sz)){
    if(walkaddr(p->pagetable, va0) != 0)
      return -1;                    // 已映射却仍缺页：权限问题
    // 栈保护页：PTE 有效但没有 PTE_U（exec 里 uvmclear 过），
    // walkaddr 也会返回 0。绝不能在这里重新映射，否则
    // mappages 会 panic("remap")。视为非法访问，交给调用者杀进程。
    pte_t *pte = walk(p->pagetable, va0, 0);
    if(pte && (*pte & PTE_V))
      return -1;
    char *mem = kalloc_order(0);
    if(mem == 0)
      return -1;
    memset(mem, 0, PGSIZE);
    if(mappages(p->pagetable, va0, PGSIZE, (uint64)mem,
                PTE_R|PTE_W|PTE_X|PTE_U) != 0){
      kfree_order(mem, 0);
      return -1;
    }
    return 0;
  }
  return -1;
}

// 解除 [addr, addr+len) 的映射：写回 MAP_SHARED 脏页、
// 释放已映射的物理页、收缩/拆分/删除对应的 VMA。
// 与 VMA 不相交的部分被忽略（与 POSIX 一致）。返回 0。
int
vma_unmap(struct proc *p, uint64 addr, uint64 len)
{
  if(len == 0)
    return 0;
  uint64 a0 = PGROUNDDOWN(addr);
  uint64 a1 = addr + len;

  for(int i = 0; i < NVMA; i++){
    struct vmarea *v = &p->vma[i];
    if(!v->valid)
      continue;
    uint64 vend = v->addr + v->len;
    if(a1 <= v->addr || a0 >= vend)
      continue;                     // 与该 VMA 不相交

    uint64 lo = a0 > v->addr ? a0 : v->addr;   // 交集 [lo, hi)
    uint64 hi = a1 < vend ? a1 : vend;

    // 1) 写回 MAP_SHARED 的脏页（PTE_D 由硬件在写访问时置位）。
    if((v->flags & MAP_SHARED) && !(v->flags & MAP_ANONYMOUS)
       && v->f && v->f->ip && v->f->writable){
      begin_op();
      ilock(v->f->ip);
      for(uint64 a = PGROUNDDOWN(lo); a < hi; a += PGSIZE){
        pte_t *pte = walk(p->pagetable, a, 0);
        if(pte == 0 || (*pte & PTE_V) == 0 || (*pte & PTE_D) == 0)
          continue;
        uint64 fileoff = v->offset + (a - v->addr);
        uint n = PGSIZE;
        if((uint64)n > vend - a)
          n = vend - a;
        if((uint64)n > v->f->ip->size - fileoff)
          n = v->f->ip->size - fileoff;
        if(n > 0)
          writei(v->f->ip, 1, a, (uint)fileoff, n);
      }
      iunlock(v->f->ip);
      end_op();
    }

    // 2) 解除映射并释放物理页（容忍尚未按需填充的洞）。
    for(uint64 a = PGROUNDDOWN(lo); a < hi; a += PGSIZE){
      pte_t *pte = walk(p->pagetable, a, 0);
      if(pte && (*pte & PTE_V)){
        kfree_order((void *)PTE2PA(*pte), 0);
        *pte = 0;
      }
    }
    sfence_vma();

    // 3) 更新 VMA：整段删除 / 去头 / 去尾 / 中间挖洞。
    if(lo == v->addr && hi == vend){
      if(v->f)
        fileclose(v->f);
      v->valid = 0;
    } else if(lo == v->addr){       // 去头
      v->offset += hi - v->addr;
      v->addr = hi;
      v->len = vend - hi;
    } else if(hi == vend){          // 去尾
      v->len = lo - v->addr;
    } else {                        // 中间挖洞：拆成两个 VMA
      struct vmarea *nv = 0;
      for(int j = 0; j < NVMA; j++){
        if(!p->vma[j].valid){
          nv = &p->vma[j];
          break;
        }
      }
      if(nv == 0)
        continue;                   // 槽满：页已释放，VMA 保留（稍偏大）
      nv->valid = 1;
      nv->addr = hi;
      nv->len = vend - hi;
      nv->prot = v->prot;
      nv->flags = v->flags;
      nv->offset = v->offset + (hi - v->addr);
      nv->f = v->f ? filedup(v->f) : 0;
      v->len = lo - v->addr;        // 原 VMA 收缩为前半段
    }
  }
  return 0;
}

// fork 时继承：拷贝 VMA 表并共享文件引用。
// 注意 mmap 区的物理页不复制 —— 子进程缺页时会独立填充
// （匿名映射得到全新零页，文件映射从文件重新读入）。
void
vma_copy(struct proc *from, struct proc *to)
{
  for(int i = 0; i < NVMA; i++){
    struct vmarea *v = &from->vma[i];
    if(v->valid){
      to->vma[i] = *v;
      if(v->f)
        filedup(v->f);
    }
  }
  to->mmap_top = from->mmap_top;
}

// exit / exec 时释放整个 mmap 区。
void
vma_close(struct proc *p)
{
  for(int i = 0; i < NVMA; i++){
    struct vmarea *v = &p->vma[i];
    if(v->valid)
      vma_unmap(p, v->addr, v->len);
  }
}
