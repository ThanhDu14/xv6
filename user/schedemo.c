// schedemo: see yield() + scheduler at work, from user space.
//   $ schedemo
// Child "tinh" (compute) never makes a syscall: the only way it loses the
// CPU is a timer interrupt -> usertrap -> yield(). Child "ngu" (sleeper)
// calls sleep(1) in a loop: it gives the CPU up itself via sleep() -> sched().
// Parent prints both children's state and nsched every 3 ticks.

#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/sysinfo.h"
#include "user/user.h"

static struct sysinfo si;   // ~40 KB: static, not on the stack

static char *stname[] = {"unused", "used", "sleep", "runble", "run", "zombie"};

static void
show(int t, int a, int b)
{
  if(sysinfo(&si) < 0){
    printf("sysinfo failed\n");
    exit(1);
  }
  printf("%d\t|", t);
  int pids[2] = {a, b};
  for(int k = 0; k < 2; k++){
    struct procinfo *p = 0;
    for(int i = 0; i < si.nproc; i++)
      if(si.procs[i].pid == pids[k])
        p = &si.procs[i];
    if(p)
      printf(" %s\tnsched=%d\t|", stname[p->state], p->nsched);
    else
      printf(" (da thoat)\t\t|");
  }
  printf("\n");
}

int
main(void)
{
  int a = fork();
  if(a == 0){
    // compute-bound: no syscalls at all for a long time
    volatile unsigned long x = 0;
    for(unsigned long i = 0; i < 600000000UL; i++)
      x += i;
    exit(0);
  }

  int b = fork();
  if(b == 0){
    // I/O-like: sleeps 1 tick at a time
    for(int i = 0; i < 30; i++)
      sleep(1);
    exit(0);
  }

  printf("tick\t| tinh: pid %d, khong syscall\t| ngu: pid %d, sleep(1)\n", a, b);
  int t0 = uptime();
  for(int r = 0; r < 8; r++){
    show(uptime() - t0, a, b);
    sleep(3);
  }
  kill(a);
  wait(0);
  wait(0);
  exit(0);
}
