#include "types.h"
#include "riscv.h"
#include "param.h"
#include "defs.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "sysinfo.h"

#define offsetof(type, member) __builtin_offsetof(type, member)

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return wait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int n;

  argint(0, &n);
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;


  argint(0, &n);
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}


#ifdef LAB_PGTBL
#define PGACCESS_MAX_PAGES 64

uint64
sys_pgaccess(void)
{
  uint64 va, mask_va;
  int npages;
  struct proc *p = myproc();
  pte_t *ptes[PGACCESS_MAX_PAGES];

  argaddr(0, &va);
  argint(1, &npages);
  argaddr(2, &mask_va);

  if(npages < 0 || npages > PGACCESS_MAX_PAGES)
    return -1;

  uint64 base = PGROUNDDOWN(va);
  uint64 sz_aligned = PGROUNDUP(p->sz);
  int in_usermem = (npages == 0)
    ? (va <= sz_aligned)
    : (base < sz_aligned && (uint64)npages <= (sz_aligned - base) / PGSIZE);
  int in_usyscall = (base == USYSCALL && npages <= 1);
  if(!in_usermem && !in_usyscall)
    return -1;

  uint64 abits = 0;
  for(int i = 0; i < npages; i++){
    pte_t *pte = walk(p->pagetable, base + (uint64)i * PGSIZE, 0);
    if(pte != 0 && (*pte & PTE_V) != 0 && (*pte & PTE_U) != 0 && (*pte & PTE_A) != 0){
      ptes[i] = pte;
      abits |= (1UL << i);
    }
  }

  if(npages <= 32){
    uint abits32 = (uint)abits;
    if(copyout(p->pagetable, mask_va, (char *)&abits32, sizeof(abits32)) < 0)
      return -1;
  } else {
    if(copyout(p->pagetable, mask_va, (char *)&abits, sizeof(abits)) < 0)
      return -1;
  }

  if(abits != 0){
    for(int i = 0; i < npages; i++){
      if(abits & (1UL << i))
        *ptes[i] &= ~PTE_A;
    }
    sfence_vma();
  }

  return 0;
}
#endif

// Lab 0: remember the mask of syscall numbers whose return
// values should be printed for the calling process.
uint64
sys_trace(void)
{
  int mask;

  argint(0, &mask);
  myproc()->tracemask = mask;
  return 0;
}

// sysinfo(struct sysinfo *info)
// Lab 1: the open files of the whole system and the processes that
// are not UNUSED. Lab 2: plus the amount of free physical memory.
// struct sysinfo is ~40KB, more than the 4KB kernel stack, so every
// entry is copied out to its own place in the user's struct.
// Return 0, or -1 on a bad pointer.
uint64
sys_sysinfo(void)
{
  uint64 addr;
  int nfile, nproc;
  uint64 freemem;
  struct proc *p = myproc();

  argaddr(0, &addr);

  nfile = filesysinfo(addr + offsetof(struct sysinfo, files));
  if(nfile < 0)
    return -1;
  nproc = procsysinfo(addr + offsetof(struct sysinfo, procs));
  if(nproc < 0)
    return -1;
  freemem = kfreemem();

  if(copyout(p->pagetable, addr + offsetof(struct sysinfo, nfile),
             (char *)&nfile, sizeof(nfile)) < 0 ||
     copyout(p->pagetable, addr + offsetof(struct sysinfo, nproc),
             (char *)&nproc, sizeof(nproc)) < 0 ||
     copyout(p->pagetable, addr + offsetof(struct sysinfo, freemem),
             (char *)&freemem, sizeof(freemem)) < 0)
    return -1;
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}
