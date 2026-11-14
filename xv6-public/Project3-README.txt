COP 6611 - Graduate Operating Systems
Project 3: Virtual Memory (sbrk, Lazy Allocation, and Locality-Aware Allocation)

========================================================================
GROUP INFORMATION & SYSTEM ENVIRONMENT
========================================================================
* Group Members: Mandar Dhamale, Nadika Poudel, Sakina Rao
* Contact Email: mandardhamale@usf.edu
* Group Continuity: YES - Our group members are the exact same as Project 2.
* Operating System: Ubuntu 24.04 LTS (64-bit Linux, x86_64)
* Processor / Target Architecture: x86_64 host compiling 32-bit x86 (elf_i386) target binaries
* Compiler & Toolchain: GNU GCC (gcc-multilib) and GNU Make
* Emulator: QEMU (qemu-system-i386) with 2 CPUs (-smp 2) and 512 MB RAM


========================================================================
PART 1: Understanding sbrk() (20 points)
========================================================================

1. Modified Implementation of sys_sbrk() (in sysproc.c):
--------------------------------------------------------
In sysproc.c, we modified sys_sbrk(void) by removing the call to growproc(n) and instead directly incrementing myproc()->sz by n and returning the old size (addr):

int
sys_sbrk(void)
{
  int addr;
  int n;

  if(argint(0, &n) < 0)
    return -1;
  addr = myproc()->sz;
  myproc()->sz += n;
  return addr;
}

2. How Page Allocation is Implemented in Original xv6:
------------------------------------------------------
In the original xv6 kernel, dynamic memory allocation is performed eagerly whenever a user process invokes sbrk(n):
  a) sys_sbrk() (in sysproc.c) retrieves the integer argument n via argint(0, &n), records the current process size addr = myproc()->sz, and calls growproc(n) (in proc.c).
  b) If n > 0, growproc(n) calls allocuvm(curproc->pgdir, sz, sz + n) (in vm.c) to allocate physical memory and page table mappings from the old size up to sz + n. (If n < 0, it calls deallocuvm() to unmap and free pages).
  c) allocuvm() rounds oldsz up to the next page boundary via PGROUNDUP(oldsz) and loops page-by-page (incrementing by PGSIZE = 4096 bytes) up to newsz:
     - For each page, it calls kalloc() (in kalloc.c) to allocate a 4 KB physical frame from the kernel's free list and zeroes it using memset(mem, 0, PGSIZE).
     - It then calls mappages(pgdir, (char*)a, PGSIZE, V2P(mem), PTE_W|PTE_U) (in vm.c), which uses walkpgdir(pgdir, a, 1) to locate (or allocate) the Page Table Page and writes the physical frame address V2P(mem) into the Page Table Entry (PTE) with flags PTE_P (Present), PTE_W (Writable), and PTE_U (User-accessible).
  d) Finally, growproc() updates curproc->sz = sz and calls switchuvm(curproc) to reload the CR3 page directory register (flushing the TLB), and sys_sbrk() returns the old size addr.

3. What Breaks and Why It Breaks When growproc() is Removed:
------------------------------------------------------------
When we boot xv6 with the modified sys_sbrk() and run any command in the shell (such as "echo hi" or "ls"), xv6 immediately fails with the following kernel error message and kills the child shell process:

  $ echo hi
  pid 3 sh: trap 14 err 6 on cpu 0 eip 0x12c4 addr 0x4004--kill proc
  $ ls
  pid 4 sh: trap 14 err 6 on cpu 0 eip 0x12c4 addr 0x4004--kill proc

Why this happens:
  - When a command is entered in the xv6 shell (sh.c), the main shell forks a child shell process (PID 3) and calls parsecmd(buf) to parse the command string into a command struct (e.g., execcmd()).
  - execcmd() calls the user-space memory allocator malloc() (in umalloc.c), which calls morecore() -> sbrk(4096 * sizeof(Header)) to request heap memory from the kernel.
  - Prior to sbrk(), the process's initial address space size (myproc()->sz) is 0x4000 (16 KB = 4 pages: code/data, guard page, user stack).
  - Our modified sys_sbrk() returns the old boundary 0x4000 and increments myproc()->sz without calling growproc(n). Consequently, no physical frames are allocated via kalloc() and no Page Table Entries (PTEs) are created via mappages() for virtual addresses >= 0x4000 (their PTE_P present bit remains 0).
  - Immediately after sbrk() returns 0x4000, morecore() in umalloc.c (at instruction pointer eip = 0x12c4) attempts to write header metadata (up->s.size = nu) to virtual address 0x4004 (addr 0x4004).
  - Because virtual page 0x4000 is not marked present (PTE_P == 0) in the page table, the x86 MMU raises hardware interrupt 14 (T_PGFLT - Page Fault) with error code 6 (binary 110: bit 0 = 0 [page not present], bit 1 = 1 [write access], bit 2 = 1 [user-mode access]).
  - Because trap() in trap.c does not yet have a page fault handler for T_PGFLT, execution falls into the default case, prints the "trap 14 err 6 ... addr 0x4004--kill proc" message, sets myproc()->killed = 1, and terminates the child shell before it can exec the command.

4. Significance of the sbrk() System Call in xv6:
-------------------------------------------------
The sbrk(n) ("set program break") system call is the fundamental interface between user-space dynamic memory management and the kernel's virtual memory subsystem in xv6:
  - It adjusts the process's "program break" (myproc()->sz), which defines the upper boundary of the process's contiguous virtual address space (heap segment).
  - User-level allocators like malloc() and free() (in umalloc.c) cannot directly manipulate hardware page tables or allocate physical memory frames; they rely on sbrk(n) to request additional virtual address space from the kernel as the heap grows.
  - Under eager allocation, sbrk(n) immediately backs the new virtual address range with physical memory; under lazy allocation, sbrk(n) records the legal heap upper bound (myproc()->sz) so the kernel's page fault handler knows whether a faulting virtual address (from rcr2()) is a valid heap access that should be mapped on demand or an invalid out-of-bounds memory access that should terminate the process.


========================================================================
PART 2: Implementing Lazy Page Allocation (45 points)
========================================================================

1. Overview of Lazy Page Allocation Design:
-------------------------------------------
Instead of eagerly allocating physical memory frames when a process calls sbrk(n), lazy page allocation splits heap growth into two phases:
  - Phase 1 (Virtual Address Space Reservation in sys_sbrk()): When a user process calls sbrk(n) with n > 0, the kernel only increases curproc->sz by n without allocating physical frames. (If n < 0, deallocuvm() unmaps and frees the shrunk range).
  - Phase 2 (On-Demand Physical Frame Allocation on T_PGFLT): When the process first accesses an unmapped virtual address within its valid address space (addr < myproc()->sz), the hardware MMU triggers a page fault (trap 14, T_PGFLT). The kernel's trap handler catches T_PGFLT, allocates one 4 KB physical page via kalloc(), zeroes it via memset(), and maps it into the process's page table via mappages().

2. File-by-File Implementation Details:
---------------------------------------
  a) sysproc.c (sys_sbrk, lines 45-64):
     - Validates that the requested size change stays within valid user virtual memory bounds (0 <= addr + n < KERNBASE).
     - For n >= 0: Increments curproc->sz += n lazily without calling growproc(n).
     - For n < 0: Calls deallocuvm(curproc->pgdir, addr, addr + n) to free any physical pages in the shrunk region, updates curproc->sz, and refreshes the TLB via switchuvm(curproc).

  b) trap.c (Page Fault Handler for T_PGFLT, lines 17-20 and 85-133):
     - Defined the global constant `const int LAZY_ALLOC_PAGES = 1;` and declared `int mappages(pde_t *pgdir, void *va, uint size, uint pa, int perm);` and `pte_t *walkpgdir(pde_t *pgdir, const void *va, int alloc);`.
     - Added `case T_PGFLT:` inside `trap(struct trapframe *tf)`:
       1. Reads the faulting virtual address using `uint fault_va = rcr2();` and verifies `myproc() != 0 && fault_va < myproc()->sz`.
       2. Rounds the faulting address down to the nearest page boundary using `uint a = PGROUNDDOWN(fault_va);`.
       3. Checks the Page Table Entry (`pte = walkpgdir(myproc()->pgdir, (char*)a, 0)`) to confirm the page is currently unmapped (`pte == 0 || (*pte & PTE_P) == 0`). This ensures protection faults on present pages (such as stack overflow into the user stack guard page where PTE_P == 1 and PTE_U == 0) still fall through and terminate the offending process.
       4. Allocates one physical page (`kalloc()`), clears it with zeros (`memset(mem, 0, PGSIZE)`), and maps it into `myproc()->pgdir` at virtual address `a` with `PTE_W | PTE_U` permissions using `mappages()`.

  c) vm.c (Supporting Lazy Pages Across fork() and Kernel Access, lines 35, 60, 320-335, 355-356):
     - Removed `static` from `mappages()` and `walkpgdir()` so they can be invoked from `trap.c`.
     - Updated `copyuvm()` (called by `fork()`): When `sh` or another user process calls `malloc()` (which calls `sbrk(32768)` for 8 pages), only the pages actually touched before `fork()` have `PTE_P` set. We replaced the `panic("copyuvm: pte should exist")` and `panic("copyuvm: page not present")` calls with `continue;` so `fork()` cleanly skips unallocated lazy pages while still copying all allocated pages.
     - Updated `uva2ka()` to return 0 safely when `pte == 0 || (*pte & PTE_P) == 0`.

  d) sh.c (Supporting Execution in Any Folder, lines 74-94):
     - In `runcmd()` (`case EXEC:`), added a fallback check so that when the shell's current working directory is changed via `cd <folder>`, relative command names (`echo`, `ls`, `cat`, `wc`, `mkdir`, etc.) automatically resolve to `/<cmd>` if not found in the current subdirectory.

3. Verification of Rubric Requirements:
---------------------------------------
  - Simple commands in root directory (`/`): Verified `echo`, `ls`, `cat README`, `wc README`, `mkdir testdir`, and pipelines (`cat README | grep xv6`, `cat README | wc`).
  - Simple commands inside subdirectories (`/testdir`): Verified `cd testdir`, `echo inside testdir > test.txt`, `cat test.txt`, `wc test.txt`, `mkdir subdir`, and `ls`. All programs execute and terminate cleanly.


========================================================================
PART 3: Implementing Locality-Aware Allocation (15 points)
========================================================================

1. Overview of Locality-Aware Page Allocation:
----------------------------------------------
While standard lazy allocation (`ALLOCATOR=LAZY`) allocates only 1 physical page (4 KB) per page fault (`LAZY_ALLOC_PAGES = 1`), locality-aware allocation (`ALLOCATOR=LOCALITY`) exploits spatial locality by allocating and mapping 3 contiguous pages (`LOCALITY_ALLOC_PAGES = 3`) on each page fault:
  - Page 1: `a = PGROUNDDOWN(fault_va)` (the page containing the offending virtual address)
  - Page 2: `a + PGSIZE` (first subsequent page)
  - Page 3: `a + 2 * PGSIZE` (second subsequent page)

2. Makefile and Compile-Time Flag Configuration (lines 99-117):
---------------------------------------------------------------
We updated `Makefile` to accept the `ALLOCATOR` build variable:
  - `make qemu ALLOCATOR=LAZY` (default if `ALLOCATOR` is omitted; passes `-DALLOC_LAZY` in `CFLAGS`)
  - `make qemu ALLOCATOR=LOCALITY` (passes `-DALLOC_LOCALITY` in `CFLAGS`)
We also added a sentinel dependency `.allocator_$(ALLOC_CLEAN)` on `trap.o` so switching between `ALLOCATOR=LAZY` and `ALLOCATOR=LOCALITY` automatically rebuilds the kernel image without requiring a manual `make clean`.

3. Implementation in trap.c (lines 17-20 and 85-133):
-----------------------------------------------------
  - Defined global constants `const int LAZY_ALLOC_PAGES = 1;` and `const int LOCALITY_ALLOC_PAGES = 3;`.
  - In `case T_PGFLT:`, selected `num_pages = LOCALITY_ALLOC_PAGES` when compiled with `-DALLOC_LOCALITY` and `num_pages = LAZY_ALLOC_PAGES` otherwise.
  - Iterated `for(i = 0; i < num_pages; i++)` over `curr_va = a + i * PGSIZE` (ensuring `curr_va < KERNBASE` and skipping any page already marked `PTE_P`), allocating physical memory via `kalloc()`, zeroing with `memset(mem, 0, PGSIZE)`, and mapping with `mappages(myproc()->pgdir, (char*)curr_va, PGSIZE, V2P(mem), PTE_W|PTE_U)`.


========================================================================
PART 4: Evaluating & Explaining Allocators (20 points)
========================================================================

Part A: Diagnostic Print Statements & Screenshots of Both Allocators [6 points]
-------------------------------------------------------------------------------
Inside `trap.c` (`case T_PGFLT:`, lines 121-127), we added concise diagnostic logging for each page allocated in response to a page fault:
  - Under `ALLOCATOR=LAZY`:
    `[LAZY] Page fault at VA 0x%x (pid %d %s): allocated page 0x%x`
  - Under `ALLOCATOR=LOCALITY`:
    `[LOCALITY] Page fault at VA 0x%x (pid %d %s): allocated page 0x%x (%d/%d)`

Relevant terminal screenshots running the basic commands (`echo`, `ls`, `cat`, `wc`, `mkdir`, and inside `testdir`) for both allocators have been saved in `screenshots/`:
  - `screenshots/part1_sbrk_page_fault.png`
  - `screenshots/part2_lazy_allocation.png` / `screenshots/part4_lazy_commands.png` (`ALLOCATOR=LAZY`)
  - `screenshots/part3_locality_allocation.png` / `screenshots/part4_locality_commands.png` (`ALLOCATOR=LOCALITY`)


Part B: Implementation Explanation of Lazy and Locality-Aware Allocation [8 points]
-----------------------------------------------------------------------------------
Following the page-fault handling sequence covered in class and the textbook (trap to OS -> save processor state -> read faulting address from CR2 -> verify address is within valid process bounds -> allocate physical frame -> zero and map into page table -> resume instruction), we modified five specific locations in the xv6 codebase:
  1. `sysproc.c` (`sys_sbrk`, lines 45-64):
     - Validates `0 <= addr + n < KERNBASE`.
     - For `n >= 0`, defers physical page allocation by only incrementing `curproc->sz += n` and returning the old size `addr`.
     - For `n < 0`, calls `deallocuvm(curproc->pgdir, addr, addr + n)` and `switchuvm(curproc)` to unmap and free shrunk pages.
  2. `trap.c` (`T_PGFLT` page fault handler, lines 17-20 and 85-133):
     - Declares `mappages()` and `walkpgdir()` and defines global constants `const int LAZY_ALLOC_PAGES = 1;` and `const int LOCALITY_ALLOC_PAGES = 3;`.
     - In `case T_PGFLT:` (before the default trap kill handler), verifies `myproc() != 0 && rcr2() < myproc()->sz`, reads the offending virtual address via `fault_va = rcr2()`, and rounds down to the page boundary via `a = PGROUNDDOWN(fault_va)`.
     - Checks `walkpgdir(myproc()->pgdir, (char*)a, 0)` to confirm `pte == 0 || (*pte & PTE_P) == 0` so protection faults on present pages (such as the user stack guard page) still terminate the process.
     - Selects `num_pages = LOCALITY_ALLOC_PAGES` (3) when compiled with `-DALLOC_LOCALITY` and `LAZY_ALLOC_PAGES` (1) otherwise, then loops `i = 0 .. num_pages - 1` over `curr_va = a + i * PGSIZE` (while `curr_va < KERNBASE`), calling `kalloc()`, `memset(mem, 0, PGSIZE)`, and `mappages(myproc()->pgdir, (char*)curr_va, PGSIZE, V2P(mem), PTE_W|PTE_U)`.
  3. `vm.c` (`walkpgdir`, `mappages`, `copyuvm`, `uva2ka`, lines 35, 60, 320-335, 355-356):
     - Removes `static` from `walkpgdir()` and `mappages()`.
     - Updates `copyuvm()` to `continue;` (skip unmapped lazy pages where `pte == 0` or `(*pte & PTE_P) == 0`) instead of panicking during `fork()`.
     - Updates `uva2ka()` to check `pte == 0 || (*pte & PTE_P) == 0`.
  4. `Makefile` (lines 99-117):
     - Adds `ALLOCATOR` flag support (`make qemu ALLOCATOR=LAZY` -> `-DALLOC_LAZY`, `make qemu ALLOCATOR=LOCALITY` -> `-DALLOC_LOCALITY`) and `.allocator_$(ALLOC_CLEAN)` rebuild tracking on `trap.o`.
  5. `sh.c` (`runcmd` `case EXEC:`, lines 74-94):
     - Adds a fallback to `/<cmd>` when executing relative command names so `echo`, `ls`, `cat`, `wc`, and `mkdir` work inside any subdirectory after `cd`.


Part C: How the Page Fault Print Statements Show Correctness [6 points]
-----------------------------------------------------------------------
1. Why 2 Page Faults Occur in `sh` for Every Simple Command (`echo`, `ls`, `cat`, `wc`, `mkdir`):
   - Observed Output under `ALLOCATOR=LAZY`:
     $ echo hello
     [LAZY] Page fault at VA 0x4004 (pid 3 sh): allocated page 0x4000
     [LAZY] Page fault at VA 0xbfa4 (pid 3 sh): allocated page 0xb000
     hello
   - Observed Output under `ALLOCATOR=LOCALITY`:
     $ echo hello
     [LOCALITY] Page fault at VA 0x4004 (pid 3 sh): allocated page 0x4000 (1/3)
     [LOCALITY] Page fault at VA 0x4004 (pid 3 sh): allocated page 0x5000 (2/3)
     [LOCALITY] Page fault at VA 0x4004 (pid 3 sh): allocated page 0x6000 (3/3)
     [LOCALITY] Page fault at VA 0xbfa4 (pid 3 sh): allocated page 0xb000 (1/3)
     [LOCALITY] Page fault at VA 0xbfa4 (pid 3 sh): allocated page 0xc000 (2/3)
     [LOCALITY] Page fault at VA 0xbfa4 (pid 3 sh): allocated page 0xd000 (3/3)
     hello
   - Why this proves correctness:
     When a user enters a command in `sh`, the forked child shell calls `parsecmd()` -> `execcmd()` -> `malloc()` (in `umalloc.c`). Because the child shell's free list is empty, `morecore()` requests 4096 `Header` units (`4096 * 8 = 32,768` bytes = `0x8000` bytes = 8 pages) via `sbrk(32768)`. This grows `myproc()->sz` from `0x4000` to `0xc000` lazily without mapping physical frames.
     * Fault #1 (`VA 0x4004`, page `0x4000`): `morecore()` writes the block size header (`hp->s.size = nu`) at `0x4004`, triggering a page fault on the 1st page (`0x4000`).
     * Fault #2 (`VA 0xbfa4`, page `0xb000`): K&R `malloc()` carves the requested `execcmd` structure from the high-address tail of the 8-page free chunk (`p += p->s.size`, landing at `0xbfa0` inside the 8th page `0xb000`) and writes `p->s.size = nunits` at `0xbfa4`, triggering a second page fault on page `0xb000`.

2. Where `LAZY` and `LOCALITY` Behave Differently & Why Those Differences Indicate Correctness:
   - Under `LAZY`: Each of the 2 page faults allocates 1 physical page (4 KB) at the exact page-aligned boundary (`0x4000` and `0xb000`), for a total of 2 pages (8 KB) allocated out of the 8 pages (32 KB) requested by `sbrk(32768)` (saving 24 KB of RAM).
   - Under `LOCALITY`: Fault #1 at `0x4004` allocates 3 contiguous pages (`0x4000`, `0x5000`, `0x6000`), and Fault #2 at `0xbfa4` allocates 3 contiguous pages (`0xb000`, `0xc000`, `0xd000`), for a total of 6 physical pages (24 KB). Because `umalloc` jumps from the 1st page (`0x4000`) directly to the 8th page (`0xb000`), `0xb000` lies outside the 3-page window pre-mapped at `0x4000`. By contrast, when a program sequentially accesses contiguous pages (`0x4000` -> `0x5000` -> `0x6000`), `LOCALITY` reduces page faults from 3 down to 1 (a 66.7% reduction) because `0x5000` and `0x6000` are already mapped.


Part D (Additional Analysis): Failure Edge Cases & Advantages/Disadvantages
---------------------------------------------------------------------------
1. Why Both Allocators Might Fail on Certain Commands:
   - Passing Unmapped Lazy User Buffers Directly to System Calls (`read`, `write`, `pipe`, `copyout`): Kernel routines like `copyout()` walk `pgdir` in software via `uva2ka()` without triggering a hardware fault, returning `-1` if `PTE_P == 0`.
   - `fork()` (`copyuvm()`) on Unallocated Pages: Stock `copyuvm()` panics if any page in `[0, sz)` is unmapped unless updated to skip unmapped PTEs (`continue;`).
   - Physical Memory Overcommitment and Delayed OOM Kills: `sys_sbrk(n)` succeeds even when requesting more memory than total RAM (`PHYSTOP`), causing the process to be killed later during `T_PGFLT` when `kalloc()` returns `0`.
   - Negative `sbrk(n)` and `KERNBASE` Boundary: Shrinking the heap requires `deallocuvm()`, and `LOCALITY` must guard `curr_va < KERNBASE` to avoid colliding with kernel mappings.

2. Advantages and Disadvantages of Each Allocator:
   - Lazy Page Allocation (`ALLOCATOR=LAZY` — 1 Page per Page Fault):
     * Advantages: Optimal memory efficiency (zero internal over-allocation; 8 KB vs. 24 KB in `sh`), O(1) `sbrk()` execution, minimal per-fault latency (4 KB zeroed per trap).
     * Disadvantages: High trap overhead on sequential workloads (N traps for N contiguous pages), no spatial prefetching.
   - Locality-Aware Page Allocation (`ALLOCATOR=LOCALITY` — 3 Pages per Page Fault):
     * Advantages: Up to 3x fewer page faults on spatially local workloads (66.7% fewer traps), amortized trap handling cost across 3 pages, still lazier than eager `sbrk()`.
     * Disadvantages: Memory waste on sparse access patterns (maps unused pages `0x5000`, `0x6000`, `0xc000`, `0xd000` in `sh`), higher per-fault latency (12 KB zeroed per trap), higher memory pressure.
