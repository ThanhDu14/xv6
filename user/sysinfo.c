#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/sysinfo.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  struct sysinfo info;

  if(sysinfo(&info) < 0){
    fprintf(2, "sysinfo failed\n");
    exit(1);
  }
  printf("free memory: %l bytes (%l pages)\n", info.freemem, info.freemem / PGSIZE);
  printf("active processes: %l\n", info.nproc);
  exit(0);
}
