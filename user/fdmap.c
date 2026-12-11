// fdmap: draw the result of sysinfo() as a text diagram:
//   1. process tree
//   2. each process: fd --> ftable[i] --> object (console / pipe / file name)
//   3. each pipe: which process writes, which process reads
//
//   $ fdmap
//   $ cat README | fdmap       (catch cat while it is blocked on the pipe)
//   $ grep . README | fdmap

#include "kernel/param.h"
#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/fs.h"
#include "kernel/sysinfo.h"
#include "user/user.h"

#define MAXINUM 200   // NINODES in mkfs

static struct sysinfo si;              // ~40KB: too big for the stack
static char names[MAXINUM][DIRSIZ+1];  // inum -> name, from the root directory

static char *
statename(int s)
{
  static char *n[] = { "unused", "used", "sleep", "runnable", "run", "zombie" };
  return (s >= 0 && s < 6) ? n[s] : "?";
}

static char *
typename(int t)
{
  static char *n[] = { "none", "pipe", "inode", "device" };
  return (t >= 0 && t < 4) ? n[t] : "?";
}

// print s, then spaces up to width w
static void
pad(char *s, int w)
{
  printf("%s", s);
  for(int n = strlen(s); n < w; n++)
    printf(" ");
}

static void
padint(int x, int w)
{
  char b[16];
  int i = sizeof(b) - 1;
  b[i] = 0;
  if(x == 0)
    b[--i] = '0';
  int neg = x < 0;
  if(neg) x = -x;
  while(x > 0){ b[--i] = '0' + x % 10; x /= 10; }
  if(neg) b[--i] = '-';
  pad(&b[i], w);
}

// The snapshot is taken first; reading "/" afterwards does not change it.
static void
loadnames(void)
{
  struct dirent de;
  int fd = open("/", O_RDONLY);
  if(fd < 0)
    return;
  while(read(fd, &de, sizeof(de)) == sizeof(de)){
    if(de.inum == 0 || de.inum >= MAXINUM || names[de.inum][0])
      continue;
    memmove(names[de.inum], de.name, DIRSIZ);
    names[de.inum][DIRSIZ] = 0;
  }
  close(fd);
}

static struct fileinfo *
entry(int idx)
{
  for(int i = 0; i < si.nfile; i++)
    if(si.files[i].idx == idx)
      return &si.files[i];
  return 0;
}

// what the struct file points to, in words
static void
describe(struct fileinfo *f)
{
  char *nm = (f->inum > 0 && f->inum < MAXINUM && names[f->inum][0]) ? names[f->inum] : 0;
  if(f->type == SI_FD_DEVICE){
    printf("%s (thiet bi, major %d)", nm ? nm : "?", f->major);
  } else if(f->type == SI_FD_PIPE){
    printf("ong pipe, dau %s", f->readable ? "DOC" : "GHI");
  } else if(f->type == SI_FD_INODE){
    if(f->itype == T_DIR){
      printf("thu muc %s (inode %d)", nm ? nm : "?", f->inum);
    } else {
      struct stat st;
      printf("file %s (inode %d)", nm ? nm : "?", f->inum);
      if(nm && stat(nm, &st) == 0)
        printf(", off %d / %d byte", f->off, (int)st.size);
      else
        printf(", off %d", f->off);
    }
  }
}

// 1. process tree --------------------------------------------------------

static void
tree(int ppid, char *prefix)
{
  int kids[NPROC], n = 0;
  for(int i = 0; i < si.nproc; i++)
    if(si.procs[i].ppid == ppid)
      kids[n++] = i;
  for(int k = 0; k < n; k++){
    struct procinfo *p = &si.procs[kids[k]];
    int last = (k == n - 1);
    printf("%s%s%s(%d)  %s, nsched=%d\n", prefix,
           ppid == 0 ? "" : (last ? "`-- " : "|-- "),
           p->name, p->pid, statename(p->state), p->nsched);
    char next[64];
    int len = strlen(prefix);
    if(len + 5 >= sizeof(next))
      continue;
    strcpy(next, prefix);
    if(ppid != 0)
      strcpy(next + len, last ? "    " : "|   ");
    tree(p->pid, next);
  }
}

// 2. fd --> ftable --> object ---------------------------------------------

static void
fdtable(void)
{
  for(int i = 0; i < si.nproc; i++){
    struct procinfo *p = &si.procs[i];
    printf("\n%s (pid %d)  ofile[]:\n", p->name, p->pid);
    if(p->nofile == 0)
      printf("  (khong co fd nao)\n");
    for(int j = 0; j < p->nofile; j++){
      struct fileinfo *f = entry(p->fileidx[j]);
      printf("  fd ");
      padint(p->fds[j], 3);
      printf("--> ftable[");
      padint(p->fileidx[j], 0);
      printf("] ");
      if(p->fileidx[j] < 10) printf(" ");
      if(f == 0){
        printf("?\n");
        continue;
      }
      pad(typename(f->type), 7);
      printf("%s%s ref=", f->readable ? "r" : "-", f->writable ? "w" : "-");
      padint(f->ref, 3);
      printf("--> ");
      describe(f);
      printf("\n");
    }
  }
}

// 3. who points to each struct file, and pipes ----------------------------

static void
holders(struct fileinfo *f)
{
  for(int i = 0; i < si.nproc; i++){
    struct procinfo *p = &si.procs[i];
    int first = 1;
    for(int j = 0; j < p->nofile; j++){
      if(p->fileidx[j] != f->idx)
        continue;
      if(first)
        printf(" %s(%d):fd%d", p->name, p->pid, p->fds[j]);
      else
        printf(",%d", p->fds[j]);
      first = 0;
    }
  }
}

static void
reverse(void)
{
  printf("\nftable nhin nguoc (ai dang tro vao moi o):\n");
  for(int i = 0; i < si.nfile; i++){
    struct fileinfo *f = &si.files[i];
    printf("  [");
    padint(f->idx, 0);
    printf("] ");
    if(f->idx < 10) printf(" ");
    pad(typename(f->type), 7);
    printf("ref=");
    padint(f->ref, 3);
    printf("<--");
    holders(f);
    printf("\n");
  }
}

static void
writerof(struct fileinfo *f)
{
  for(int i = 0; i < si.nproc; i++){
    struct procinfo *p = &si.procs[i];
    for(int j = 0; j < p->nofile; j++)
      if(p->fileidx[j] == f->idx)
        printf("%s(%d) fd%d ", p->name, p->pid, p->fds[j]);
  }
}

static void
pipes(void)
{
  int any = 0;
  for(int i = 0; i < si.nfile; i++){
    struct fileinfo *w = &si.files[i];
    if(w->type != SI_FD_PIPE || !w->writable)
      continue;
    // pipealloc() takes two free ftable slots, read end first, so the
    // read end is usually the slot just below the write end.
    struct fileinfo *r = entry(w->idx - 1);
    if(r && !(r->type == SI_FD_PIPE && r->readable))
      r = 0;
    if(!any)
      printf("\nDong du lieu qua pipe (ghep dau ghi [i] voi dau doc [i-1]):\n");
    any = 1;
    printf("  ");
    writerof(w);
    printf("==> [%d] =====(ong 512 byte)=====> ", w->idx);
    if(r){
      printf("[%d] ==> ", r->idx);
      writerof(r);
      if(r->npid == 0) printf("(khong ai doc)");
    } else {
      printf("(dau doc da dong)");
    }
    printf("\n");
  }
  for(int i = 0; i < si.nfile; i++){
    struct fileinfo *r = &si.files[i];
    if(r->type != SI_FD_PIPE || !r->readable)
      continue;
    struct fileinfo *w = entry(r->idx + 1);
    if(w && w->type == SI_FD_PIPE && w->writable)
      continue;   // already printed above
    if(!any)
      printf("\nDong du lieu qua pipe:\n");
    any = 1;
    printf("  (dau ghi da dong) =====(ong)=====> [%d] ==> ", r->idx);
    writerof(r);
    printf("\n");
  }
}

int
main(int argc, char *argv[])
{
  if(sysinfo(&si) < 0){
    fprintf(2, "fdmap: sysinfo failed\n");
    exit(1);
  }
  loadnames();

  printf("=== Cay process (%d process khac UNUSED) ===\n", si.nproc);
  tree(0, "");

  printf("\n=== fd --> ftable --> doi tuong (%d o ftable dang dung) ===", si.nfile);
  fdtable();
  reverse();
  pipes();

  exit(0);
}
