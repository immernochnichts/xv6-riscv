#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "proc.h"
#include "vmtrace.h"
#include "vmt_ringbuf.h"

static struct vm_event events[VMTBUFSZ];
static struct ring_buf vmebuf;
void* vmebuf_chan;
struct proc *vmtrace_proc = 0;

int event_id = 0;
struct spinlock event_id_lock;

// override the write() syscall to go here on major device 2
int
vmtracewrite(int user_src, uint64 src, int n)
{
  char buf[32]; // move batches from user space to uart.
  int i = 0;

  while (i < n) {
    int nn = sizeof(buf);
    if (nn > n - i)
      nn = n - i;
    if (either_copyin(buf, user_src, src + i, nn) == -1)
      break;
    uartwrite_x(buf, nn, 1);
    i += nn;
  }

  return i;
}

void
vmtraceinit(void) // uartinit is called in consoleinit (console.c)
{
  devsw[VMTRACE].write = vmtracewrite;

  vmebuf.buf = events;
  vmebuf.size = VMTBUFSZ;
  vmebuf.head = 0;
  vmebuf.tail = 0;
  initlock(&vmebuf.lock, "vmebuf");

  vmebuf_chan = &vmebuf;

  initlock(&event_id_lock, "event_id");
}

int vmtrace_isbufempty()
{
  acquire(&vmebuf.lock);
  int f = ring_buf_is_empty(&vmebuf);
  release(&vmebuf.lock);
  return f;
}

void vmtrace_printeventk(struct vm_event* e)
{
  char cause_string[96];
  int cause_string_idx = 0;

  printk("\n--vm_event--\nid:%d\ntstamp:%lu\nrange_start:\t0x%lx\nrange_end:\t0x%lx\npid:%d\n", e->id, e->timestamp, e->range_start, e->range_end, e->pid);

  for (uint8 i = 0; i < e->cause_sp; i++)
  {
    switch (e->cause_stack[i])
    {
    case NONE:
      strncpy(&cause_string[cause_string_idx], "NONE", 4);
      cause_string_idx += 4;
      break;
    case FORK:
      strncpy(&cause_string[cause_string_idx], "FORK", 4);
      cause_string_idx += 4;
      break;
    case EXEC:
      strncpy(&cause_string[cause_string_idx], "EXEC", 4);
      cause_string_idx += 4;
      break;
    case MALLOC:
      strncpy(&cause_string[cause_string_idx], "MALLOC", 6);
      cause_string_idx += 6;
      break;
    case SBRK:
      strncpy(&cause_string[cause_string_idx], "SBRK", 4);
      cause_string_idx += 4;
      break;
    case PROCINIT:
      strncpy(&cause_string[cause_string_idx], "PROCINIT", 8);
      cause_string_idx += 8;
      break;
    case ALLOCPROC:
      strncpy(&cause_string[cause_string_idx], "ALLOCPROC", 9);
      cause_string_idx += 9;
      break;
    case PROCPGTBL:
      strncpy(&cause_string[cause_string_idx], "PROCPGTBL", 9);
      cause_string_idx += 9;
      break;
    case MAPPAGES:
      strncpy(&cause_string[cause_string_idx], "MAPPAGES", 8);
      cause_string_idx += 8;
      break;
    case KVMMAKE:
      strncpy(&cause_string[cause_string_idx], "KVMMAKE", 7);
      cause_string_idx += 7;
      break;
    case KVMMAP:
      strncpy(&cause_string[cause_string_idx], "KVMMAP", 6);
      cause_string_idx += 6;
      break;
    case MAPKSTACKS:
      strncpy(&cause_string[cause_string_idx], "MAPKSTACKS", 10);
      cause_string_idx += 10;
      break;
    case UVMCOPY:
      strncpy(&cause_string[cause_string_idx], "UVMCOPY", 7);
      cause_string_idx += 7;
      break;
    case UVMALLOC:
      strncpy(&cause_string[cause_string_idx], "UVMALLOC", 8);
      cause_string_idx += 8;
      break;
    case USERINIT:
      strncpy(&cause_string[cause_string_idx], "UVMALLOC", 8);
      cause_string_idx += 8;
      break;
    case GROWPROC:
      strncpy(&cause_string[cause_string_idx], "GROWPROC", 8);
      cause_string_idx += 8;
      break;
    default:
      break;
    }

    if (i < e->cause_sp - 1) {
      strncpy(&cause_string[cause_string_idx], " -> ", 4);
      cause_string_idx += 4;
    }
  }
  cause_string[cause_string_idx] = '\0';
  
  printk("cause_sp:%d\ncause_stack:%s\nvalid:%d\nerror:%d\n\n", e->cause_sp, cause_string, e->valid, e->error);
}

// 0 on success, -1 on failure
int vmtrace_popevent(struct vm_event* e)
{
  #ifndef VMTRACEENABLE
  return -1;
  #endif

  acquire(&vmebuf.lock);
  if (ring_buf_is_empty(&vmebuf))
  {
    release(&vmebuf.lock);
    return -1;
  }

  ring_buf_getevent(&vmebuf, e);
  release(&vmebuf.lock);
  return 0;
}

// no process locks must be held when
// calling this function
// send event to vmebuf
// sets event's valid flag to 0
// 0 on success, -1 on failure
int vmtrace_pushevent(struct vm_event* e)
{
  #ifndef VMTRACEENABLE
  return -1;
  #endif

  acquire(&vmebuf.lock);
  if (ring_buf_is_full(&vmebuf))
  {
    vmebuf.events_lost++;
    //int t = vmebuf.events_lost;
    release(&vmebuf.lock);
    //printk("vmebuf full; events lost: %d\n", t);
    e->valid = 0;
    return -1;
  }

  ring_buf_putevent(&vmebuf, e);
  release(&vmebuf.lock); // accidentally deleted this line so kernel crashed

  if (vmtrace_proc) { // wakeup vmtrace
    acquire(&vmtrace_proc->lock);
    if (vmtrace_proc->chan == vmebuf_chan) {
      vmtrace_proc->chan = 0;

      if (vmtrace_proc->state == SLEEPING) {
        vmtrace_proc->state = RUNNABLE;
      }
    }
    release(&vmtrace_proc->lock);
  }

  e->valid = 0;
  return 0;
}

int vmtrace_causestackempty(struct vm_event* e)
{
  return e->cause_sp == 0;
}

// returns 1 if successful otherwise 0
int vmtrace_pushcause(struct vm_event* e, uint8 cause)
{
  if (e->cause_sp < VM_EVENT_CAUSE_STACK_SIZE) {
    e->cause_stack[e->cause_sp] = cause;
    e->cause_sp++;
    return 1;
  }
  
  return 0;
}

// returns NONE if stack's empty
uint8 vmtrace_popcause(struct vm_event* e)
{
  if (vmtrace_causestackempty(e)) {
    return NONE;
  }

  e->cause_sp--;
  uint8 cause = e->cause_stack[e->cause_sp];
  return cause;
}

// returns NONE if stack's empty
uint8 vmtrace_peekcause(struct vm_event* e)
{
  if (vmtrace_causestackempty(e)) {
    return NONE;
  }

  return e->cause_stack[e->cause_sp - 1];
}

int vmtrace_causestackcontains(struct vm_event *e, uint8 cause)
{
  for (uint8 i = 0; i < e->cause_sp; i++) {
    if (e->cause_stack[i] == cause) {
      return 1;
    }
  }
  
  return 0;
}

void vmtrace_vmeinit(struct vm_event *e, uint64 range_start, uint64 range_end)
{
  e->id = vmtrace_genid();
  e->timestamp = r_time();
  e->range_start = range_start;
  e->range_end = range_end;
  e->valid = 1;
}

extern struct vm_event kernelvme;
extern struct vm_event kernelprevvme;

// static int causes_are_equal(struct vm_event *p, struct vm_event *c)
// {
//   if (p->cause_sp != c->cause_sp) {
//     return 0;
//   }

//   for (int i = 0; i < c->cause_sp; i++) {
//     if (p->cause_stack[i] != c->cause_stack[i]) {
//       return 0;
//     }
//   }
  
//   return 1;
// }

void vmtrace_mergeorsend(uint64 new_range_start, uint64 new_range_end)
{
    //struct vm_event *prev_event;
    struct vm_event *current_event;
    struct proc *p = myproc();

    if (p == 0) {
        //prev_event = &kernelprevvme;
        current_event = &kernelvme;
    } else {
        //prev_event = &p->prev_event;
        current_event = &p->current_event;
    }

    /* merging bullshit
    if (!prev_event->valid) {
        *prev_event = *current_event;
        vmtrace_vmeinit(prev_event, new_range_start, new_range_end);
    } else if (prev_event->valid) {
      if (prev_event->range_end == new_range_start && causes_are_equal(prev_event, current_event)) { // merge
        prev_event->range_end = new_range_end;
      } else { // merge impossible
        //if (prev_event == &kernelprevvme) {
        //vmtrace_printeventk(prev_event);
        //}

        vmtrace_pushevent(prev_event);
      }
    }
    */
    vmtrace_vmeinit(current_event, new_range_start, new_range_end);
    vmtrace_pushevent(current_event);
}

int vmtrace_genid()
{
  int id;

  acquire(&event_id_lock);
  id = event_id;
  event_id++;
  release(&event_id_lock);

  return id;
}