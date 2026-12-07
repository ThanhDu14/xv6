#include "kernel/param.h"
#include "kernel/fcntl.h"
#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/memlayout.h"
#include "user/user.h"

void ugetpid_test();
void pgaccess_test();
void pgaccess_extended_test();
void usyscall_readonly_test();

int
main(int argc, char *argv[])
{
  ugetpid_test();
  pgaccess_test();
  pgaccess_extended_test();
  usyscall_readonly_test();
  printf("pgtbltest: all tests succeeded\n");
  exit(0);
}

char *testname = "???";

void
err(char *why)
{
  printf("pgtbltest: %s failed: %s, pid=%d\n", testname, why, getpid());
  exit(1);
}

void
ugetpid_test()
{
  int i;

  printf("ugetpid_test starting\n");
  testname = "ugetpid_test";

  for (i = 0; i < 64; i++) {
    int ret = fork();
    if (ret != 0) {
      wait(&ret);
      if (ret != 0)
        exit(1);
      continue;
    }
    if (getpid() != ugetpid())
      err("missmatched PID");
    exit(0);
  }
  printf("ugetpid_test: OK\n");
}

void
pgaccess_test()
{
  char *buf;
  unsigned int abits;
  printf("pgaccess_test starting\n");
  testname = "pgaccess_test";
  buf = malloc(32 * PGSIZE);
  if (pgaccess(buf, 32, &abits) < 0)
    err("pgaccess failed");
  buf[PGSIZE * 1] += 1;
  buf[PGSIZE * 2] += 1;
  buf[PGSIZE * 30] += 1;
  if (pgaccess(buf, 32, &abits) < 0)
    err("pgaccess failed");
  if (abits != ((1 << 1) | (1 << 2) | (1 << 30)))
    err("incorrect access bits set");
  free(buf);
  printf("pgaccess_test: OK\n");
}

volatile int global_data_var = 7;

void
pgaccess_extended_test()
{
  printf("pgaccess_extended_test starting\n");
  testname = "pgaccess_extended_test";

  // 1. GC scan across [0, stack] including Stack Guard Page (PTE_V=1, PTE_U=0)
  unsigned int stack_probe = 0;
  uint64 stack_va = PGROUNDDOWN((uint64)&stack_probe);
  uint64 guard_va = stack_va - PGSIZE;
  int guard_idx = (int)(guard_va / PGSIZE);
  int stack_idx = guard_idx + 1;
  if (stack_idx < 64) {
    uint64 gc_bits = 0;
    if (pgaccess((void *)0, stack_idx + 1, &gc_bits) < 0)
      err("initial full-space GC pgaccess failed");
    global_data_var += 1;
    stack_probe = 123;
    if (pgaccess((void *)0, stack_idx + 1, &gc_bits) < 0)
      err("second full-space GC pgaccess failed");
    if ((gc_bits & (1UL << 0)) == 0)
      err("text page bit not set during GC scan");
    if ((gc_bits & (1UL << stack_idx)) == 0)
      err("user stack bit not set during GC scan");
    if ((gc_bits & (1UL << guard_idx)) != 0)
      err("stack guard page reported accessed bit");

    // Verify chunking invariance starting directly on Stack Guard Page
    unsigned int chunk_bits = 0xdeadbeefU;
    stack_probe += 1;
    if (pgaccess((void *)guard_va, 2, &chunk_bits) < 0)
      err("chunked guard+stack pgaccess failed");
    if (chunk_bits != (1U << 1))
      err("chunked guard+stack bits mismatch");
  }

  // 2. Clear-on-read, read-only vs write access, bit 0 & bit 31, and stack canary check
  char *raw = malloc(33 * PGSIZE);
  if (raw == 0)
    err("malloc 33 pages failed");
  char *aligned = (char *)PGROUNDUP((uint64)raw);

  struct {
    uint64 canary_before;
    unsigned int abits;
    uint64 canary_after;
  } guard_frame;
  guard_frame.canary_before = 0x1122334455667788ULL;
  guard_frame.abits = 0xffffffffU;
  guard_frame.canary_after = 0x8877665544332211ULL;

  if (pgaccess(aligned, 32, &guard_frame.abits) < 0)
    err("initial clear pgaccess failed");
  if (pgaccess(aligned, 32, &guard_frame.abits) < 0)
    err("second clear pgaccess failed");
  if (guard_frame.abits != 0)
    err("PTE_A was not cleared after pgaccess");

  aligned[0] = 42;
  volatile char sink = aligned[PGSIZE * 15];
  (void)sink;
  aligned[PGSIZE * 31] = 99;

  if (pgaccess(aligned, 32, &guard_frame.abits) < 0)
    err("boundary 0/15/31 pgaccess failed");
  if (guard_frame.abits != ((1U << 0) | (1U << 15) | (1U << 31)))
    err("incorrect bits for 0/15/31");
  if (guard_frame.canary_before != 0x1122334455667788ULL ||
      guard_frame.canary_after != 0x8877665544332211ULL)
    err("stack buffer overrun around 32-bit abits");

  // Re-access same pages (0 and 15) to verify PTE_A is set again after clearing + TLB flush
  sink = aligned[0];
  sink = aligned[PGSIZE * 15];
  if (pgaccess(aligned, 32, &guard_frame.abits) < 0)
    err("re-access pgaccess failed");
  if (guard_frame.abits != ((1U << 0) | (1U << 15)))
    err("re-access bits not detected");

  // 3. Uninitialized 32-bit abits high-bytes clearing check (npages = 4 < 8)
  guard_frame.abits = 0xdeadbeefU;
  aligned[PGSIZE * 2] += 1;
  if (pgaccess(aligned, 4, &guard_frame.abits) < 0)
    err("4-page pgaccess failed");
  if (guard_frame.abits != (1U << 2))
    err("high bytes of uninitialized 32-bit abits were not zeroed");
  if (guard_frame.canary_before != 0x1122334455667788ULL ||
      guard_frame.canary_after != 0x8877665544332211ULL)
    err("canary corrupted on 4-page pgaccess");

  // 4. Atomicity when copyout fails (including straddling top of heap): PTE_A must NOT be lost
  aligned[PGSIZE * 7] += 1;
  if (pgaccess(aligned, 32, (void *)0x0) != -1)
    err("accepted read-only text pointer as mask");
  if (pgaccess(aligned, 32, (void *)USYSCALL) != -1)
    err("accepted read-only USYSCALL pointer as mask");
  if (pgaccess(aligned, 32, (void *)0xffffffffffffffffULL) != -1)
    err("accepted invalid high pointer as mask");
  if (pgaccess(aligned, 32, (void *)(PGROUNDUP((uint64)sbrk(0)) - 2)) != -1)
    err("accepted mask straddling unmapped heap boundary");
  if (pgaccess(aligned, 32, &guard_frame.abits) < 0)
    err("post-failure pgaccess failed");
  if (guard_frame.abits != (1U << 7))
    err("PTE_A lost after failed copyout");

  free(raw);

  // 5. 64-page scan + Cross-page valid unaligned 64-bit mask buffer check
  char *buf64 = malloc(64 * PGSIZE);
  if (buf64 == 0)
    err("malloc 64 pages failed");
  char *m2 = sbrk(2 * PGSIZE);
  if ((uint64)m2 == 0xffffffffffffffffULL)
    err("sbrk 2 pages for cross-page mask failed");
  uint64 *cross64 = (uint64 *)(m2 + PGSIZE - 3);
  if (pgaccess(buf64, 64, cross64) < 0)
    err("initial 64-page cross-page pgaccess failed");
  buf64[PGSIZE * 0] += 1;
  buf64[PGSIZE * 31] += 1;
  buf64[PGSIZE * 32] += 1;
  buf64[PGSIZE * 63] += 1;
  if (pgaccess(buf64, 64, cross64) < 0)
    err("64-page cross-page pgaccess failed");
  if (*cross64 != ((1ULL << 0) | (1ULL << 31) | (1ULL << 32) | (1ULL << 63)))
    err("incorrect 64-page cross-page access bits");
  sbrk(-2 * PGSIZE);

  // 6. Fork isolation check: child's page accesses must not set parent's PTE_A
  uint64 abits64 = 0;
  int pid = fork();
  if (pid < 0)
    err("fork failed");
  if (pid == 0) {
    buf64[PGSIZE * 10] += 1;
    buf64[PGSIZE * 20] += 1;
    exit(0);
  }
  int st = 0;
  wait(&st);
  if (st != 0)
    err("child failed");
  if (pgaccess(buf64, 64, &abits64) < 0)
    err("parent pgaccess after fork failed");
  if (abits64 != 0)
    err("child memory access leaked PTE_A to parent");

  // 7. USYSCALL page access check
  unsigned int usys_mask = 0xdeadbeefU;
  if (pgaccess((void *)USYSCALL, 1, &usys_mask) < 0)
    err("USYSCALL clear pgaccess failed");
  if (ugetpid() != getpid())
    err("ugetpid mismatch");
  if (pgaccess((void *)(USYSCALL + 128), 1, &usys_mask) < 0)
    err("USYSCALL check pgaccess failed");
  if (usys_mask != 1)
    err("USYSCALL access bit not set after ugetpid()");

  // 8. Invalid arguments, heap boundaries, reclaimed sbrk page & kernel protection checks
  uint64 cur_brk = (uint64)sbrk(0);
  if (cur_brk % PGSIZE != 0) {
    if ((uint64)sbrk((int)(PGROUNDUP(cur_brk) - cur_brk)) == 0xffffffffffffffffULL)
      err("align sbrk failed");
  }
  unsigned int tmp = 0xdeadbeefU;
  if (pgaccess(sbrk(0), 0, &tmp) != 0 || tmp != 0)
    err("npages=0 at sbrk(0) failed or did not zero tmp");
  if (pgaccess(buf64, 0, (void *)0xffffffffffffffffULL) != -1)
    err("npages=0 invalid mask succeeded");

  // Straddling top of heap must fail without clearing PTE_A of valid last page
  char *last_page = sbrk(0) - PGSIZE;
  if (pgaccess(last_page, 1, &tmp) < 0)
    err("clear last heap page failed");
  *last_page += 1;
  if (pgaccess(last_page, 2, &tmp) != -1)
    err("range straddling sbrk(0) succeeded");
  if (pgaccess(last_page, 1, &tmp) < 0 || tmp != 1)
    err("last heap page PTE_A lost when range check failed");

  // Reclaimed page via sbrk(-PGSIZE) must be rejected
  char *reclaimed = sbrk(PGSIZE);
  sbrk(-PGSIZE);
  if (pgaccess(reclaimed, 1, &tmp) != -1)
    err("reclaimed sbrk page succeeded");

  if (pgaccess(buf64, -1, &tmp) != -1)
    err("negative npages succeeded");
  if (pgaccess(buf64, 65, &tmp) != -1)
    err("npages > 64 succeeded");
  if (pgaccess((void *)USYSCALL, 2, &tmp) != -1)
    err("USYSCALL straddling TRAPFRAME succeeded");
  if (pgaccess((void *)MAXVA, 1, &tmp) != -1)
    err("MAXVA succeeded");
  if (pgaccess((void *)(MAXVA - 16), 2, &tmp) != -1)
    err("unaligned near-MAXVA succeeded");
  if (pgaccess((void *)0xfffffffffffff000ULL, 2, &tmp) != -1)
    err("uint64 overflow va succeeded");
  if (pgaccess((void *)TRAPFRAME, 1, &tmp) != -1)
    err("TRAPFRAME succeeded");
  if (pgaccess((void *)TRAMPOLINE, 1, &tmp) != -1)
    err("TRAMPOLINE succeeded");
  if (pgaccess((void *)KERNBASE, 1, &tmp) != -1)
    err("unallocated KERNBASE virtual address succeeded");

  free(buf64);
  printf("pgaccess_extended_test: OK\n");
}

void
usyscall_readonly_test()
{
  printf("usyscall_readonly_test starting (expect scause 0xf store fault)\n");
  testname = "usyscall_readonly_test";

  int pid = fork();
  if (pid < 0)
    err("fork failed");
  if (pid == 0) {
    volatile struct usyscall *u = (volatile struct usyscall *)USYSCALL;
    u->pid = 99999;
    exit(0);
  } else {
    int st = 0;
    wait(&st);
    if (st == 0)
      err("USYSCALL page is writable from user space");
  }
  printf("usyscall_readonly_test: OK\n");
}
