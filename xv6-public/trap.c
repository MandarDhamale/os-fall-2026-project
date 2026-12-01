#include "types.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "mmu.h"
#include "proc.h"
#include "x86.h"
#include "traps.h"
#include "spinlock.h"

// Interrupt descriptor table (shared by all CPUs).
struct gatedesc idt[256];
extern uint vectors[];  // in vectors.S: array of 256 entry pointers
struct spinlock tickslock;
uint ticks;

int mappages(pde_t *pgdir, void *va, uint size, uint pa, int perm);
pte_t *walkpgdir(pde_t *pgdir, const void *va, int alloc);
const int LAZY_ALLOC_PAGES = 1;
const int LOCALITY_ALLOC_PAGES = 3;

void
tvinit(void)
{
  int i;

  for(i = 0; i < 256; i++)
    SETGATE(idt[i], 0, SEG_KCODE<<3, vectors[i], 0);
  SETGATE(idt[T_SYSCALL], 1, SEG_KCODE<<3, vectors[T_SYSCALL], DPL_USER);

  initlock(&tickslock, "time");
}

void
idtinit(void)
{
  lidt(idt, sizeof(idt));
}

//PAGEBREAK: 41
void
trap(struct trapframe *tf)
{
  if(tf->trapno == T_SYSCALL){
    if(myproc()->killed)
      exit();
    myproc()->tf = tf;
    syscall();
    if(myproc()->killed)
      exit();
    return;
  }

  switch(tf->trapno){
  case T_IRQ0 + IRQ_TIMER:
    if(cpuid() == 0){
      acquire(&tickslock);
      ticks++;
      wakeup(&ticks);
      release(&tickslock);
    }
    lapiceoi();
    break;
  case T_IRQ0 + IRQ_IDE:
    ideintr();
    lapiceoi();
    break;
  case T_IRQ0 + IRQ_IDE+1:
    // Bochs generates spurious IDE1 interrupts.
    break;
  case T_IRQ0 + IRQ_KBD:
    kbdintr();
    lapiceoi();
    break;
  case T_IRQ0 + IRQ_COM1:
    uartintr();
    lapiceoi();
    break;
  case T_IRQ0 + 7:
  case T_IRQ0 + IRQ_SPURIOUS:
    cprintf("cpu%d: spurious interrupt at %x:%x\n",
            cpuid(), tf->cs, tf->eip);
    lapiceoi();
    break;
  case T_PGFLT:
    if(myproc() != 0 && rcr2() < myproc()->sz){
      uint fault_va = rcr2();
      uint a = PGROUNDDOWN(fault_va);
      pte_t *pte = walkpgdir(myproc()->pgdir, (char*)a, 0);
      if(pte == 0 || (*pte & PTE_P) == 0){
        char *mem;
        int i;
        int alloc_ok = 1;
#ifdef ALLOC_LOCALITY
        int num_pages = LOCALITY_ALLOC_PAGES;
#else
        int num_pages = LAZY_ALLOC_PAGES;
#endif
        for(i = 0; i < num_pages; i++){
          uint curr_va = a + i * PGSIZE;
          if(curr_va >= KERNBASE)
            break;
          pte_t *curr_pte = walkpgdir(myproc()->pgdir, (char*)curr_va, 0);
          if(curr_pte != 0 && (*curr_pte & PTE_P) != 0)
            continue;
          mem = kalloc();
          if(mem == 0){
            cprintf("page alloc: out of memory\n");
            myproc()->killed = 1;
            alloc_ok = 0;
            break;
          }
          memset(mem, 0, PGSIZE);
          if(mappages(myproc()->pgdir, (char*)curr_va, PGSIZE, V2P(mem), PTE_W|PTE_U) < 0){
            cprintf("page alloc: mappages failed\n");
            kfree(mem);
            myproc()->killed = 1;
            alloc_ok = 0;
            break;
          }
#ifdef ALLOC_LOCALITY
          // cprintf("[LOCALITY] Page fault at VA 0x%x (pid %d %s): allocated page 0x%x (%d/%d)\n",
          //         fault_va, myproc()->pid, myproc()->name, curr_va, i + 1, num_pages);
#else
          // cprintf("[LAZY] Page fault at VA 0x%x (pid %d %s): allocated page 0x%x\n",
          //         fault_va, myproc()->pid, myproc()->name, curr_va);
#endif
        }
        if(alloc_ok)
          break;
      }
    }
    // Fall through

  //PAGEBREAK: 13
  default:
    if(myproc() == 0 || (tf->cs&3) == 0){
      // In kernel, it must be our mistake.
      cprintf("unexpected trap %d from cpu %d eip %x (cr2=0x%x)\n",
              tf->trapno, cpuid(), tf->eip, rcr2());
      panic("trap");
    }
    // In user space, assume process misbehaved.
    cprintf("pid %d %s: trap %d err %d on cpu %d "
            "eip 0x%x addr 0x%x--kill proc\n",
            myproc()->pid, myproc()->name, tf->trapno,
            tf->err, cpuid(), tf->eip, rcr2());
    myproc()->killed = 1;
  }

  // Force process exit if it has been killed and is in user space.
  // (If it is still executing in the kernel, let it keep running
  // until it gets to the regular system call return.)
  if(myproc() && myproc()->killed && (tf->cs&3) == DPL_USER)
    exit();

  // Force process to give up CPU on clock tick.
  // If interrupts were on while locks held, would need to check nlock.
  if(myproc() && myproc()->state == RUNNING &&
     tf->trapno == T_IRQ0+IRQ_TIMER){
    myproc()->ticks_running++;
#ifdef SCHED_PRIORITYRR
    myproc()->quantum_ticks++;
    if(myproc()->quantum_ticks >= rr_time_quantum){
      myproc()->quantum_ticks = 0;
      yield();
    }
#else
    yield();
#endif
  }

  // Check if the process has been killed since we yielded
  if(myproc() && myproc()->killed && (tf->cs&3) == DPL_USER)
    exit();
}
