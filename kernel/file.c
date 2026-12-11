//
// Support functions for system calls that involve file descriptors.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "fs.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "file.h"
#include "stat.h"
#include "proc.h"
#include "sysinfo.h"

struct devsw devsw[NDEV];
struct {
  struct spinlock lock;
  struct file file[NFILE];
} ftable;

void
fileinit(void)
{
  initlock(&ftable.lock, "ftable");
}

// Allocate a file structure.
struct file*
filealloc(void)
{
  struct file *f;

  acquire(&ftable.lock);
  for(f = ftable.file; f < ftable.file + NFILE; f++){
    if(f->ref == 0){
      f->ref = 1;
      release(&ftable.lock);
      return f;
    }
  }
  release(&ftable.lock);
  return 0;
}

// Increment ref count for file f.
struct file*
filedup(struct file *f)
{
  acquire(&ftable.lock);
  if(f->ref < 1)
    panic("filedup");
  f->ref++;
  release(&ftable.lock);
  return f;
}

// Close file f.  (Decrement ref count, close when reaches 0.)
void
fileclose(struct file *f)
{
  struct file ff;

  acquire(&ftable.lock);
  if(f->ref < 1)
    panic("fileclose");
  if(--f->ref > 0){
    release(&ftable.lock);
    return;
  }
  ff = *f;
  f->ref = 0;
  f->type = FD_NONE;
  release(&ftable.lock);

  if(ff.type == FD_PIPE){
    pipeclose(ff.pipe, ff.writable);
  } else if(ff.type == FD_INODE || ff.type == FD_DEVICE){
    begin_op();
    iput(ff.ip);
    end_op();
  }
}

// Get metadata about file f.
// addr is a user virtual address, pointing to a struct stat.
int
filestat(struct file *f, uint64 addr)
{
  struct proc *p = myproc();
  struct stat st;
  
  if(f->type == FD_INODE || f->type == FD_DEVICE){
    ilock(f->ip);
    stati(f->ip, &st);
    iunlock(f->ip);
    if(copyout(p->pagetable, addr, (char *)&st, sizeof(st)) < 0)
      return -1;
    return 0;
  }
  return -1;
}

// Read from file f.
// addr is a user virtual address.
int
fileread(struct file *f, uint64 addr, int n)
{
  int r = 0;

  if(f->readable == 0)
    return -1;

  if(f->type == FD_PIPE){
    r = piperead(f->pipe, addr, n);
  } else if(f->type == FD_DEVICE){
    if(f->major < 0 || f->major >= NDEV || !devsw[f->major].read)
      return -1;
    r = devsw[f->major].read(1, addr, n);
  } else if(f->type == FD_INODE){
    ilock(f->ip);
    if((r = readi(f->ip, 1, addr, f->off, n)) > 0)
      f->off += r;
    iunlock(f->ip);
  } else {
    panic("fileread");
  }

  return r;
}

// Write to file f.
// addr is a user virtual address.
int
filewrite(struct file *f, uint64 addr, int n)
{
  int r, ret = 0;

  if(f->writable == 0)
    return -1;

  if(f->type == FD_PIPE){
    ret = pipewrite(f->pipe, addr, n);
  } else if(f->type == FD_DEVICE){
    if(f->major < 0 || f->major >= NDEV || !devsw[f->major].write)
      return -1;
    ret = devsw[f->major].write(1, addr, n);
  } else if(f->type == FD_INODE){
    // write a few blocks at a time to avoid exceeding
    // the maximum log transaction size, including
    // i-node, indirect block, allocation blocks,
    // and 2 blocks of slop for non-aligned writes.
    // this really belongs lower down, since writei()
    // might be writing a device like the console.
    int max = ((MAXOPBLOCKS-1-1-2) / 2) * BSIZE;
    int i = 0;
    while(i < n){
      int n1 = n - i;
      if(n1 > max)
        n1 = max;

      begin_op();
      ilock(f->ip);
      if ((r = writei(f->ip, 1, addr + i, f->off, n1)) > 0)
        f->off += r;
      iunlock(f->ip);
      end_op();

      if(r != n1){
        // error from writei
        break;
      }
      i += r;
    }
    ret = (i == n ? n : -1);
  } else {
    panic("filewrite");
  }

  return ret;
}

// Index of f in ftable.file[].
int
fileindex(struct file *f)
{
  return f - ftable.file;
}

// For sysinfo(): copy one struct fileinfo for every open entry
// (ref > 0) of ftable to user address dst (an array of
// struct fileinfo). Return the number of entries, or -1.
int
filesysinfo(uint64 dst)
{
  struct proc *p = myproc();
  struct fileinfo fi;
  struct file *f;
  int n = 0;

  for(f = ftable.file; f < ftable.file + NFILE; f++){
    // snapshot the entry under ftable.lock.
    acquire(&ftable.lock);
    if(f->ref == 0){
      release(&ftable.lock);
      continue;
    }
    memset(&fi, 0, sizeof(fi));
    fi.idx = f - ftable.file;
    fi.type = f->type;
    fi.readable = f->readable;
    fi.writable = f->writable;
    fi.ref = f->ref;
    fi.inum = -1;
    fi.itype = -1;
    fi.major = -1;
    // f->ip stays valid while ref > 0. inum never changes;
    // type is read without the inode sleep-lock (cannot sleep
    // while holding a spinlock), which is fine for an open inode.
    if((f->type == FD_INODE || f->type == FD_DEVICE) && f->ip){
      fi.inum = f->ip->inum;
      fi.itype = f->ip->type;
    }
    if(f->type == FD_DEVICE)
      fi.major = f->major;
    if(f->type == FD_INODE)
      fi.off = f->off;
    release(&ftable.lock);

    // Find the processes that use f only after releasing
    // ftable.lock: fork() calls filedup() (ftable.lock) while it
    // holds np->lock, so taking p->lock inside ftable.lock could
    // deadlock (lock order p->lock -> ftable.lock elsewhere).
    // procfilerefs() only compares pointers, so it is harmless if
    // the entry changes in between; ref and the pid list then come
    // from two moments that are very close together.
    fi.npid = procfilerefs(f, fi.pids, &fi.nfd);

    if(copyout(p->pagetable, dst + n * sizeof(fi), (char *)&fi, sizeof(fi)) < 0)
      return -1;
    n++;
  }
  return n;
}
