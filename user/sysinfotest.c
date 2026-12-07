#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/memlayout.h"
#include "kernel/sysinfo.h"
#include "user/user.h"

void
sinfo(struct sysinfo *info)
{
  if(sysinfo(info) < 0){
    printf("FAIL: sysinfo failed\n");
    exit(1);
  }
}

uint64
countfree(void)
{
  uint64 sz0 = (uint64)sbrk(0);
  struct sysinfo info;
  uint64 n = 0;

  while(1){
    if((uint64)sbrk(PGSIZE) == 0xffffffffffffffffULL){
      break;
    }
    n += PGSIZE;
  }
  sinfo(&info);
  if(info.freemem != 0){
    printf("FAIL: there is no free mem, but sysinfo.freemem=%l\n",
      info.freemem);
    exit(1);
  }
  sbrk(-((int)((uint64)sbrk(0) - sz0)));
  return n;
}

void
testmem(void)
{
  struct sysinfo info;
  uint64 n = countfree();

  sinfo(&info);
  if(info.freemem != n){
    printf("FAIL: free mem %l (bytes) instead of %l\n", info.freemem, n);
    exit(1);
  }

  if((uint64)sbrk(PGSIZE) == 0xffffffffffffffffULL){
    printf("sbrk failed\n");
    exit(1);
  }

  sinfo(&info);
  if(info.freemem != n - PGSIZE){
    printf("FAIL: free mem %l (bytes) instead of %l\n", info.freemem, n - PGSIZE);
    exit(1);
  }

  if((uint64)sbrk(-PGSIZE) == 0xffffffffffffffffULL){
    printf("sbrk failed\n");
    exit(1);
  }

  sinfo(&info);
  if(info.freemem != n){
    printf("FAIL: free mem %l (bytes) instead of %l\n", info.freemem, n);
    exit(1);
  }
}

void
testcall(void)
{
  struct sysinfo info;

  if(sysinfo(&info) < 0){
    printf("FAIL: sysinfo failed\n");
    exit(1);
  }

  // Invalid high address, kernel base, read-only text/USYSCALL, trapframe/trampoline
  uint64 bad_addrs[] = {
    0x0ULL,
    0xeaeb0b5b00002f5eULL,
    KERNBASE,
    MAXVA,
    0xffffffffffffffffULL,
    TRAPFRAME,
    TRAMPOLINE,
#ifdef LAB_PGTBL
    USYSCALL,
#endif
  };
  for(int i = 0; i < sizeof(bad_addrs)/sizeof(bad_addrs[0]); i++){
    if(sysinfo((struct sysinfo *)bad_addrs[i]) != -1){
      printf("FAIL: sysinfo succeeded with bad argument %p\n", bad_addrs[i]);
      exit(1);
    }
  }

  // Valid unaligned struct sysinfo straddling two mapped heap pages
  char *two = sbrk(2 * PGSIZE);
  if((uint64)two == 0xffffffffffffffffULL){
    printf("FAIL: sbrk 2 pages failed\n");
    exit(1);
  }
  struct sysinfo *cross = (struct sysinfo *)(two + PGSIZE - 8);
  if(sysinfo(cross) < 0 || cross->freemem % PGSIZE != 0 || cross->nproc < 1){
    printf("FAIL: cross-page unaligned sysinfo failed\n");
    exit(1);
  }
  sbrk(-2 * PGSIZE);

  // Buffer straddling unmapped top of heap
  uint64 top = (uint64)sbrk(0);
  if(sysinfo((struct sysinfo *)(top - 8)) != -1){
    printf("FAIL: sysinfo succeeded straddling top of heap\n");
    exit(1);
  }
}

void
testproc(void)
{
  struct sysinfo info;
  uint64 nproc0, free0;
  int status;
  int pid;
  int pfd[2];

  sinfo(&info);
  nproc0 = info.nproc;
  free0 = info.freemem;

  if(pipe(pfd) < 0){
    printf("sysinfotest: pipe failed\n");
    exit(1);
  }

  pid = fork();
  if(pid < 0){
    printf("sysinfotest: fork failed\n");
    exit(1);
  }
  if(pid == 0){
    char c;
    close(pfd[1]);
    sinfo(&info);
    if(info.nproc != nproc0 + 1){
      printf("sysinfotest: FAIL child nproc is %l instead of %l\n", info.nproc, nproc0 + 1);
      exit(1);
    }
    read(pfd[0], &c, 1);
    close(pfd[0]);
    exit(0);
  }

  close(pfd[0]);
  write(pfd[1], "x", 1);
  close(pfd[1]);

  // Give child a moment to become ZOMBIE before wait()
  sleep(2);
  sinfo(&info);
  if(info.nproc != nproc0 + 1){
    printf("sysinfotest: FAIL zombie nproc is %l instead of %l\n", info.nproc, nproc0 + 1);
    exit(1);
  }

  wait(&status);
  if(status != 0)
    exit(1);

  sinfo(&info);
  if(info.nproc != nproc0){
    printf("sysinfotest: FAIL nproc is %l instead of %l\n", info.nproc, nproc0);
    exit(1);
  }
  if(info.freemem != free0){
    printf("sysinfotest: FAIL freemem leak (%l vs %l)\n", info.freemem, free0);
    exit(1);
  }
}

void
testconcurrent(void)
{
  struct sysinfo info0, info1;
  sinfo(&info0);

  int pid1 = fork();
  if(pid1 < 0){
    printf("sysinfotest: fork failed\n");
    exit(1);
  }
  if(pid1 == 0){
    for(int i = 0; i < 300; i++){
      if((uint64)sbrk(PGSIZE) != 0xffffffffffffffffULL)
        sbrk(-PGSIZE);
    }
    exit(0);
  }

  int pid2 = fork();
  if(pid2 < 0){
    printf("sysinfotest: fork failed\n");
    exit(1);
  }
  if(pid2 == 0){
    for(int i = 0; i < 80; i++){
      int c = fork();
      if(c == 0)
        exit(0);
      if(c > 0)
        wait(0);
    }
    exit(0);
  }

  for(int i = 0; i < 300; i++){
    struct sysinfo info;
    sinfo(&info);
    if(info.freemem % PGSIZE != 0 || info.nproc < 1){
      printf("sysinfotest: FAIL invalid concurrent snapshot\n");
      exit(1);
    }
  }

  int st1 = 0, st2 = 0;
  wait(&st1);
  wait(&st2);
  if(st1 != 0 || st2 != 0){
    printf("sysinfotest: FAIL concurrent worker failed\n");
    exit(1);
  }

  sinfo(&info1);
  if(info1.freemem != info0.freemem || info1.nproc != info0.nproc){
    printf("sysinfotest: FAIL post-concurrent state mismatch (%l/%l vs %l/%l)\n",
      info1.freemem, info1.nproc, info0.freemem, info0.nproc);
    exit(1);
  }
}

int
main(int argc, char *argv[])
{
  printf("sysinfotest: start\n");
  testcall();
  testmem();
  testproc();
  testconcurrent();
  printf("sysinfotest: OK\n");
  exit(0);
}
