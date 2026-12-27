#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"
#include "vmtrace.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0; // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;

  VMTRACE_PROLOGUE(SBRK)

  argint(0, &n);
  argint(1, &t);
  addr = myproc()->sz;

  if (t == SBRK_EAGER || n < 0) {
    if (growproc(n) < 0) {
      VMTRACE_EPILOGUE_ERR
      return -1;
    }
  } else {
    // Lazily allocate memory for this process: increase its memory
    // size but don't allocate memory. If the processes uses the
    // memory, vmfault() will allocate it.
    if (addr + n < addr) {
      VMTRACE_EPILOGUE_ERR
      return -1;
    }
    if (addr + n > TRAPFRAME) {
      VMTRACE_EPILOGUE_ERR
      return -1;
    }
    myproc()->sz += n;
  }
  VMTRACE_EPILOGUE
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if (n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while (ticks - ticks0 < n) {
    if (killed(myproc())) {
      release(&tickslock);
      return -1;
    }
    sleep_prepare(&ticks);
    release(&tickslock);
    sleep();
    acquire(&tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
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

// vmtrace.c
extern void* vmebuf_chan;
extern struct proc *vmtrace_proc;

// sleep until the buffer is not empty
// when awaken sends up to n events
uint64
sys_vmtread(void)
{
  static int first = 1;
  struct proc* p = myproc();
  uint64 uaddr;
  int event_count;

  if (first) {
    first = 0;
    vmtrace_proc = p;
  }

  argaddr(0, &uaddr);
  argint(1, &event_count);

  while (vmtrace_isbufempty()) {
    sleep_prepare(vmebuf_chan);
    sleep();
  }

  struct vm_event e;
  int i = 0;
  while (i < event_count &&
    (vmtrace_popevent(&e) == 0) &&
    (copyout(p->pagetable, p->sz, uaddr + i * sizeof(struct vm_event), (char*) &e, sizeof(struct vm_event)) != -1)) {
    i++;
  }

  return i;
}