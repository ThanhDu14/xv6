# =====================================================================
#  trace-grep.gdb : theo dấu lệnh  "grep hello README"  từ đầu đến cuối
#  (nhánh lab2-full; số dòng khớp với code hiện tại)
#
#  Cách dùng:
#    Terminal 1:  make qemu-gdb CPUS=1
#    Terminal 2:  gdb-multiarch          (tự nạp .gdbinit -> nối vào qemu)
#                 (gdb) source docs/trace-grep.gdb
#                 (gdb) c
#    Terminal 1:  gõ   grep hello README      (hoặc grep Unix README để có write)
#    Terminal 2:  mỗi lần dừng, đọc giá trị in ra, gõ  c  để sang chặng sau.
#                 Muốn đi sâu hơn tại 1 chặng: n / s / bt / info locals
#
#  Lọc tiến trình: trong kernel, thanh ghi tp = hartid, nên
#  cpus[$tp].proc chính là myproc(). Điều kiện dùng tên tiến trình.
#  Lưu ý: con của sh vẫn tên "sh" cho đến khi exec("grep") commit.
# =====================================================================

set pagination off
set confirm off

# ------------------------------------------------ CHẶNG 1: TIẾN TRÌNH (fork)
# B1. sh gọi fork()  (user/sh.c:168 -> ecall -> usertrap -> syscall -> sys_fork)
break fork if $_streq(cpus[$tp].proc->name, "sh")
commands
  echo \n===== [B1] sh vao fork() - kernel/proc.c:313 =====\n
  printf "cha: pid=%d name=%s sz=0x%lx pagetable=0x%lx\n", cpus[$tp].proc->pid, cpus[$tp].proc->name, cpus[$tp].proc->sz, cpus[$tp].proc->pagetable
  echo   (thu: bt  -> thay usertrap -> syscall -> sys_fork -> fork)\n
end

# B2. Con đã có trapframe copy, a0 sắp = 0
break proc.c:339 if $_streq(cpus[$tp].proc->name, "sh")
commands
  echo \n===== [B2] fork: uvmcopy xong, sap gan a0=0 cho con - proc.c:339 =====\n
  printf "con: pid=%d  pagetable=0x%lx (KHAC cha)  trapframe=0x%lx\n", np->pid, np->pagetable, np->trapframe
  printf "con: sz=0x%lx  epc=0x%lx (cung cho voi cha: sau ecall)\n", np->sz, np->trapframe->epc
  echo   (n roi p np->trapframe->a0 -> 0;  sau vong filedup: p np->ofile[0]->ref)\n
end

# B3. Con lần đầu được scheduler chọn -> swtch -> forkret
break forkret if $_streq(cpus[$tp].proc->name, "sh")
commands
  echo \n===== [B3] con chay lan dau: forkret - proc.c:554 =====\n
  printf "pid=%d state=%d (4=RUNNING) a0=%ld -> fork() tra ve 0 o con\n", cpus[$tp].proc->pid, cpus[$tp].proc->state, cpus[$tp].proc->trapframe->a0
end

# ------------------------------------------------ CHẶNG 2: PAGE TABLE (exec)
# B4. exec("grep", argv)
break kexec if $_streq(path, "grep")
commands
  echo \n===== [B4] kexec("grep") - kernel/exec.c:23 =====\n
  printf "tien trinh goi: pid=%d name=%s\n", cpus[$tp].proc->pid, cpus[$tp].proc->name
  printf "argv: %s %s %s\n", argv[0], argv[1], argv[2]
  printf "page table CU: 0x%lx  sz=0x%lx\n", cpus[$tp].proc->pagetable, cpus[$tp].proc->sz
end

# B5. Mỗi segment LOAD của ELF -> uvmalloc (dừng 2 lần: text, data)
break exec.c:65 if $_streq(path, "grep")
commands
  echo \n===== [B5] segment ELF -> uvmalloc - exec.c:65 =====\n
  printf "ph.vaddr=0x%lx memsz=0x%lx filesz=0x%lx flags=%d (5=R+X, 6=R+W)\n", ph.vaddr, ph.memsz, ph.filesz, ph.flags
  printf "page table MOI: 0x%lx  sz hien tai=0x%lx\n", pagetable, sz
end

# B6. Stack + guard page
break exec.c:86 if $_streq(path, "grep")
commands
  echo \n===== [B6] cap 2 trang stack, uvmclear trang duoi - exec.c:86 =====\n
  printf "guard page va=0x%lx  stack page va=0x%lx  sz=0x%lx\n", sz-2*4096, sz-4096, sz
end

# B7. Commit: đổi page table
break exec.c:124 if $_streq(path, "grep")
commands
  echo \n===== [B7] commit - exec.c:124 =====\n
  printf "argc=%ld  sp=0x%lx  entry(epc)=0x%lx  name=%s\n", argc, sp, elf.entry, p->name
  printf "pagetable cu=0x%lx -> moi=0x%lx\n", p->pagetable, pagetable
end

# B8. exec sắp return argc -> in page table mới bằng vmprint
break exec.c:134 if $_streq(path, "grep")
commands
  echo \n===== [B8] exec xong, return argc=3 - exec.c:134 =====\n
  printf "p->pagetable=0x%lx sz=0x%lx epc=0x%lx sp=0x%lx\n", p->pagetable, p->sz, p->trapframe->epc, p->trapframe->sp
  echo   (vmprint in ra o terminal QEMU)\n
  call vmprint(p->pagetable)
end

# ------------------------------------------------ CHẶNG 3: FILE (open)
# B9. open("README")
break sys_open if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B9] sys_open - kernel/sysfile.c:305 =====\n
  printf "ofile[0..3] = %p %p %p %p  (3 dang trong)\n", cpus[$tp].proc->ofile[0], cpus[$tp].proc->ofile[1], cpus[$tp].proc->ofile[2], cpus[$tp].proc->ofile[3]
end

# B10. Đã có fd + struct file, sắp nối f->ip
break sysfile.c:359 if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B10] filealloc + fdalloc xong - sysfile.c:359 =====\n
  printf "fd=%d  path=%s  inode: inum=%d type=%d size=%d\n", fd, path, ip->inum, ip->type, ip->size
  printf "struct file=%p ref=%d  ofile[fd]=%p\n", f, f->ref, cpus[$tp].proc->ofile[fd]
end

# ------------------------------------------------ CHẶNG 4: FILE + PAGE TABLE (read)
# B11. Mỗi read(fd=3) -> readi về địa chỉ user
break readi if user_dst == 1 && $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B11] readi -> user - kernel/fs.c:472 =====\n
  printf "inum=%d off=%d n=%d size=%d dst(va user)=0x%lx\n", ip->inum, off, n, ip->size, dst
end

# B12. copyout vừa walk xong page table của grep
break vm.c:372 if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B12] copyout: walk xong - kernel/vm.c:372 =====\n
  printf "dstva=0x%lx va0=0x%lx  L2=%d L1=%d L0=%d\n", dstva, va0, (va0>>30)&511, (va0>>21)&511, (va0>>12)&511
  printf "pte=0x%lx  flags=0x%lx  pa=0x%lx  -> ghi vao pa+0x%lx\n", *pte, *pte & 0x3ff, (*pte >> 10) << 12, dstva - va0
end

# ------------------------------------------------ CHẶNG 5: write / close / exit / wait
# B13. write(1, ...) - chỉ khi có dòng khớp (vd grep Unix README)
break sys_write if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B13] sys_write - sysfile.c:83 (fd 1 = console -> consolewrite) =====\n
  printf "ofile[1]->type=%d (3=FD_DEVICE) major=%d\n", cpus[$tp].proc->ofile[1]->type, cpus[$tp].proc->ofile[1]->major
end

# B14. close(3)
break sys_close if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B14] sys_close - sysfile.c:98 =====\n
  printf "ofile[3]=%p ref=%d (ve 0 -> iput)\n", cpus[$tp].proc->ofile[3], cpus[$tp].proc->ofile[3]->ref
end

# B15. exit(0)
break exit if $_streq(cpus[$tp].proc->name, "grep")
commands
  echo \n===== [B15] exit - proc.c:383 =====\n
  printf "pid=%d status=%d  ofile[0]->ref=%d (sh van giu)\n", cpus[$tp].proc->pid, status, cpus[$tp].proc->ofile[0]->ref
end

# B16. sh (trong wait) dọn con
break freeproc if $_streq(p->name, "grep")
commands
  echo \n===== [B16] wait -> freeproc(grep) - proc.c:169 =====\n
  printf "nguoi goi=%s  con pid=%d state=%d (5=ZOMBIE) xstate=%d sz=0x%lx pagetable=0x%lx\n", cpus[$tp].proc->name, p->pid, p->state, p->xstate, p->sz, p->pagetable
end

# ------------------------------------------------ TUỲ CHỌN: in MỌI syscall của grep (không dừng)
# Bật bằng:  enable 17     Tắt:  disable 17
break syscall if $_streq(cpus[$tp].proc->name, "grep")
commands
  silent
  printf "  [syscall] a7=%ld  pid=%d\n", cpus[$tp].proc->trapframe->a7, cpus[$tp].proc->pid
  continue
end
disable 17

echo \ntrace-grep.gdb: da dat B1..B16 (B17 = in moi syscall, dang tat).\n
echo Go  c  roi go lenh "grep hello README" trong QEMU.\n
