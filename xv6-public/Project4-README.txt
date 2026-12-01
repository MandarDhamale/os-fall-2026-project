COP 6611 - Graduate Operating Systems
Project 4: File Systems (lseek, Symbolic Links, and Large Files)

========================================================================
GROUP INFORMATION & SYSTEM ENVIRONMENT
========================================================================
* Group Members: Mandar Dhamale, Nadika Poudel, Sakina Rao
* Contact Email: mandardhamale@usf.edu
* Group Continuity: YES - Our group members are the exact same as Project 3.
* Operating System: Ubuntu 24.04 LTS (64-bit Linux, x86_64)
* Processor / Target Architecture: x86_64 host compiling 32-bit x86 (elf_i386) target binaries
* Compiler & Toolchain: GNU GCC (gcc-multilib) and GNU Make
* Emulator: QEMU (qemu-system-i386) with 2 CPUs (-smp 2) and 512 MB RAM


========================================================================
PART 1: Adding lseek Support (25 points)
========================================================================

1. Implementation of lseek() and Zero-Filling Holes in filewrite():
-------------------------------------------------------------------
  a) System Call Registration (`syscall.h`, `syscall.c`, `user.h`, `usys.S`):
     - Assigned system call number `SYS_lseek` (28) in `syscall.h`, registered `sys_lseek` in `syscalls[]` in `syscall.c`, added `SYSCALL(lseek)` in `usys.S`, and declared `int lseek(int, int);` in `user.h`.

  b) `sys_lseek(void)` Implementation (`sysfile.c`):
     - Retrieves the two arguments `(fd, offset)` using `argfd(0, 0, &f)` and `argint(1, &offset)`.
     - Validates that `f` refers to an on-disk inode (`f->type == FD_INODE && f->ip->type != T_DEV`) rather than a pipe or console device.
     - Always applies `SEEK_CUR` semantics: computes the new file offset relative to the current offset (`(int)f->off + offset`). If `(int)f->off + offset < 0`, returns `-1` without modifying `f->off`.
     - Otherwise, updates `f->off += offset` and returns the new byte offset `f->off`.

  c) Zero-Filling File Holes in `filewrite()` (`file.c`):
     - In stock xv6, `writei()` (`fs.c`) rejects writes where `off > ip->size`. When `lseek()` advances `f->off` past `f->ip->size`, a subsequent call to `filewrite()` must fill the hole `[f->ip->size, f->off)` with zero bytes (`0x00`) before writing the user buffer at `f->off`.
     - In `filewrite()` (`file.c`), before writing the user's `n` bytes, we added a loop (`while(f->ip->type != T_DEV && f->off > f->ip->size)`) that writes zero bytes from a static zeroed buffer `zeros[BSIZE]` starting at `f->ip->size` in log-safe transaction chunks (`nz <= BSIZE`) inside `begin_op()` / `ilock(f->ip)` / `writei(f->ip, zeros, f->ip->size, nz)` / `iunlock(f->ip)` / `end_op()` until `f->ip->size` catches up to `f->off`.
     - Once the hole is filled with zeros, `filewrite()` proceeds with the standard `writei()` loop at `f->off`.

2. How `lseektest.c` Demonstrates lseek() Functionality:
--------------------------------------------------------
We created the user program `lseektest.c` (compiled as `_lseektest` in `Makefile`), which performs seven verification steps on `lseek_demo.txt`:
  1. Writes `"Hello xv6 World"` (15 bytes), advancing `f->off` to 15.
  2. Calls `lseek(fd, -5)` to seek backward 5 bytes relative to the current offset (`15 -> 10`) and reads 5 bytes, confirming it reads `"World"`.
  3. Calls `lseek(fd, -9)` (`15 -> 6`), overwrites `"xv6"` in-place with `"OS!"`, rewinds to 0 via `lseek(fd, -9)`, and reads back `"Hello OS! World"`.
  4. Calls `lseek(fd, +5)` to seek 5 bytes past EOF (`size 15 -> offset 20`) and writes `"END"` (3 bytes), expanding the file size to 23 bytes.
  5. Rewinds to offset 0 via `lseek(fd, -23)`, reads all 23 bytes, and verifies that the 5-byte hole at offsets `[15..19]` was filled with `0x0 0x0 0x0 0x0 0x0` followed by `"END"` at offsets `[20..22]`.
  6. Verifies that seeking to a negative position `lseek(fd, -100)` returns `-1`.
  7. Verifies that calling `lseek(99, 0)` on an invalid file descriptor returns `-1`.


========================================================================
PART 2: Adding Support for Symbolic Links (30 points)
========================================================================

1. Implementation of Symbolic Links (`symlink`, `T_SYMLINK`, `O_NOFOLLOW`):
---------------------------------------------------------------------------
  a) File Type & Open Flag (`stat.h`, `fcntl.h`):
     - Added `#define T_SYMLINK 4` in `stat.h` to represent symbolic link inodes.
     - Added `#define O_NOFOLLOW 0x400` in `fcntl.h` (non-overlapping bit flag with `O_RDONLY = 0x000`, `O_WRONLY = 0x001`, `O_RDWR = 0x002`, and `O_CREATE = 0x200`).

  b) `sys_symlink(void)` System Call (`syscall.h`, `syscall.c`, `user.h`, `usys.S`, `sysfile.c`):
     - Registered `SYS_symlink` (29) and user prototype `int symlink(const char*, const char*);`.
     - In `sys_symlink()` (`sysfile.c`), fetched `target` and `path` via `argstr(0, &target)` and `argstr(1, &path)`.
     - Inside a file system transaction (`begin_op()` / `end_op()`), allocated a new `T_SYMLINK` inode at `path` via `create(path, T_SYMLINK, 0, 0)` (which returns 0 and fails with `-1` if `path` already exists, while allowing `target` to be a non-existent path).
     - Stored the `target` path string in the symlink inode's data block(s) via `writei(ip, target, 0, strlen(target))`, unlocked/put the inode, and returned `0`.

  c) Following Symbolic Links in `sys_open()` & Behavior of Other System Calls (`sysfile.c`, `fs.c`):
     - Added `nameiparentat()` in `fs.c` so relative symlink targets resolve relative to the directory containing the symlink (or from `/` if `target[0] == '/'`).
     - In `sys_open()` (`sysfile.c`), when opening an existing path without `O_NOFOLLOW`, if `ip->type == T_SYMLINK`, the kernel iteratively reads the target string via `readi()` and resolves the next inode until a non-`T_SYMLINK` inode is reached.
     - Cycle detection: Enforced `#define MAX_SYMLINK_DEPTH 10`; if traversal reaches depth 10 while still on a `T_SYMLINK` inode (or if any target along the chain does not exist), `sys_open()` releases locks/references, ends the transaction, and returns `-1`.
     - When `O_NOFOLLOW` is specified (`omode & O_NOFOLLOW`), `sys_open()` does not dereference the symlink and opens the `T_SYMLINK` inode directly.
     - Because symlink dereferencing is performed in `sys_open()` rather than `namei()` / `nameiparent()`, other system calls (`sys_link()`, `sys_unlink()`, etc.) operate directly on the symbolic link itself without following it.

2. How `symlinktest.c` Demonstrates Symbolic Link Functionality:
----------------------------------------------------------------
We created `symlinktest.c` (compiled as `_symlinktest` in `Makefile`), which demonstrates six scenarios:
  1. Creates `sym_target.txt` and calls `symlink("sym_target.txt", "sym_link1")`, then opens `sym_link1` with `O_RDONLY`, verifying `fstat` reports `T_FILE` (2) and `read` returns `"Hello via Symlink!"`.
  2. Opens `sym_link1` with `O_RDONLY | O_NOFOLLOW`, verifying `fstat` reports `T_SYMLINK` (4) and `read` returns the raw target path `"sym_target.txt"`.
  3. Creates a 3-hop symlink chain (`chain3 -> chain2 -> chain1 -> sym_target.txt`) and verifies `open("chain3", O_RDONLY)` recursively resolves the chain and reads `"Hello via Symlink!"`.
  4. Creates a 2-way symlink cycle (`cycleA <-> cycleB`) and verifies `open("cycleA", O_RDONLY)` detects the cycle and returns `-1`.
  5. Creates a dangling symlink (`dangling_link -> future_file.txt`) before `future_file.txt` exists, verifying `symlink()` succeeds (`0`), `open("dangling_link", O_RDONLY)` fails (`-1`), `open("dangling_link", O_RDONLY | O_NOFOLLOW)` succeeds, and after creating `future_file.txt`, `open("dangling_link", O_RDONLY)` succeeds and reads `"Now I exist!"`.
  6. Calls `link("sym_link1", "hard_to_sym")` to confirm `link()` hard-links the `T_SYMLINK` inode itself (`type = 4`, identical `ino`, `nlink = 2`), and calls `unlink()` on the symlinks to confirm `sym_target.txt` remains intact.


========================================================================
PART 3: Adding Support for Large Files (45 points)
========================================================================

1. Increasing File System Capacity (`param.h`):
-----------------------------------------------
  - Updated `#define FSSIZE 250000` (from `1000`) in `param.h`.
  - Rebuilding `fs.img` via `mkfs` produces:
    `nmeta 120 (boot, super, log blocks 30 inode blocks 26, bitmap blocks 62) blocks 249880 total 250000`

2. Doubly-Indirect Inode Layout (`fs.h`, `file.h`, `Makefile`):
---------------------------------------------------------------
  - To preserve the exact 64-byte on-disk `struct dinode` size (`addrs[13]`), we parameterized the number of doubly-indirect block pointers via `NDOUBLY` (defaulting to `2` in `fs.h` and `Makefile`):
    * `#define NDIRECT (12 - NDOUBLY)`
    * `#define NINDIRECT (BSIZE / sizeof(uint))` (= 128)
    * `#define NDINDIRECT (NINDIRECT * NINDIRECT)` (= 16,384)
    * `#define MAXFILE (NDIRECT + NINDIRECT + (NDOUBLY * NDINDIRECT))`
    * Both `struct dinode` (`fs.h`) and `struct inode` (`file.h`) declare `uint addrs[NDIRECT + 1 + NDOUBLY];` (13 entries).
  - Under the default `NDOUBLY = 2` configuration:
    * `addrs[0..9]` (`NDIRECT = 10`): 10 direct data block pointers
    * `addrs[10]` (`NDIRECT`): 1 singly-indirect block pointer (128 blocks)
    * `addrs[11]` (`NDIRECT + 1`): 1st doubly-indirect block pointer (128 * 128 = 16,384 blocks)
    * `addrs[12]` (`NDIRECT + 2`): 2nd doubly-indirect block pointer (128 * 128 = 16,384 blocks)
    * Maximum file size: `MAXFILE = 10 + 128 + 32,768 = 32,906` blocks (`16,847,872` bytes).
  - Under `NDOUBLY = 1`: `NDIRECT = 11`, `MAXFILE = 11 + 128 + 16,384 = 16,523` blocks.
  - Under `NDOUBLY = 0`: `NDIRECT = 12`, `MAXFILE = 12 + 128 = 140` blocks (original xv6).

3. Block Mapping (`bmap`) and Deallocation (`itrunc`) in `fs.c`:
----------------------------------------------------------------
  - In `bmap(struct inode *ip, uint bn)`:
    * Direct blocks (`bn < NDIRECT`) map via `ip->addrs[bn]`.
    * Singly-indirect blocks (`bn < NINDIRECT` after subtracting `NDIRECT`) map via `ip->addrs[NDIRECT]`.
    * Doubly-indirect blocks (`bn < NDOUBLY * NDINDIRECT` after subtracting `NINDIRECT`) compute:
      - `d_idx = bn / NDINDIRECT` (`0` or `1`, selecting `ip->addrs[NDIRECT + 1 + d_idx]`)
      - `rem = bn % NDINDIRECT`
      - `idx1 = rem / NINDIRECT` (level-1 index `0..127` inside the doubly-indirect block)
      - `idx2 = rem % NINDIRECT` (level-2 index `0..127` inside the secondary indirect block)
      Both levels allocate blocks lazily via `balloc()`, log updates via `log_write()`, and release buffers via `brelse()`.
  - In `itrunc(struct inode *ip)`:
    * Frees all direct blocks and the singly-indirect block, then iterates `d = 0 .. NDOUBLY - 1`: for each allocated doubly-indirect block, iterates over all `128` secondary indirect entries (`a[j]`), frees all `128` data blocks (`b[k]`) inside each secondary block, frees the secondary block itself, frees the doubly-indirect block, and zeroes `ip->addrs[NDIRECT + 1 + d]`.
  - In `filewrite()` (`file.c`), updated `max = ((MAXOPBLOCKS-1-2-2) / 2) * 512` so multi-level block allocations never exceed the log transaction limit.

4. How `bigfile.c` Demonstrates Large File Support Across All Stages:
---------------------------------------------------------------------
We created `bigfile.c` (compiled as `_bigfile` in `Makefile`), which accepts a target block count (`bigfile [num_blocks]`, defaulting to `32906`):
  - Stage 1 (`NDOUBLY=0`, original 140-block limit): Running `bigfile 16523` fails cleanly at block 140 (`ERROR: write failed at block 140`).
  - Stage 2 (`NDOUBLY=1`, 1 doubly-indirect block): Running `bigfile 16523` succeeds (`SUCCESS: Wrote all 16523 blocks`), while `bigfile 16524` fails cleanly at block 16523 (`ERROR: write failed at block 16523`).
  - Stage 3 (`NDOUBLY=2`, 2 doubly-indirect blocks — default): Running `bigfile 32906` succeeds (`SUCCESS: Wrote all 32906 blocks`), reads back sample blocks across direct, indirect, and both doubly-indirect regions to verify data integrity, and unlinks `big.file` to verify `itrunc()` frees all 32,906 data and indirect blocks cleanly. Running `bigfile 32907` fails cleanly at block 32906 (`ERROR: write failed at block 32906`), matching original xv6's failure mode at block 141.


