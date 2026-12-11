// forkdemo: what fork() means, seen from user space.
//   $ forkdemo

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

int x = 100;   // a global variable: lives in the process's memory

int
main(void)
{
  char buf[6] = {0};
  int fd = open("README", O_RDONLY);

  printf("[truoc fork] toi la pid %d, x = %d\n", getpid(), x);

  int r = fork();          // tu day co HAI process chay cung mot dong code

  if(r < 0){
    printf("fork that bai\n");
    exit(1);
  }

  if(r == 0){
    // ---- process CON ----
    printf("[con]  fork tra %d, toi la pid %d, cha la ... (khong co getppid)\n", r, getpid());
    x = 999;               // chi doi ban sao cua con
    read(fd, buf, 5);      // doc 5 byte: offset DUNG CHUNG voi cha
    printf("[con]  da doi x = %d, doc README -> \"%s\"\n", x, buf);
    exit(7);               // ma thoat 7 gui ve cho cha
  }

  // ---- process CHA ----
  int st;
  int pid = wait(&st);     // ngu cho con exit
  read(fd, buf, 5);        // doc tiep sau 5 byte con da doc
  printf("[cha]  fork tra %d (pid cua con), wait tra %d, ma thoat = %d\n", r, pid, st);
  printf("[cha]  x van = %d, doc README -> \"%s\"\n", x, buf);
  exit(0);
}
