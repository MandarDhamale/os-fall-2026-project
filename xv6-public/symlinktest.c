#include "types.h"
#include "stat.h"
#include "user.h"
#include "fcntl.h"

int
main(int argc, char *argv[])
{
  int fd, fd2, r;
  char buf[64];
  struct stat st1, st2;

  printf(1, "=== Part 2: Symbolic Links (symlink) Test ===\n");

  // Clean up any leftover test files
  unlink("sym_target.txt");
  unlink("sym_link1");
  unlink("chain1");
  unlink("chain2");
  unlink("chain3");
  unlink("cycleA");
  unlink("cycleB");
  unlink("dangling_link");
  unlink("future_file.txt");
  unlink("hard_to_sym");

  // 1. Create target file and symbolic link to it
  fd = open("sym_target.txt", O_CREATE | O_RDWR);
  if(fd < 0){
    printf(1, "ERROR: failed to create sym_target.txt\n");
    exit();
  }
  write(fd, "Hello via Symlink!", 18);
  close(fd);

  r = symlink("sym_target.txt", "sym_link1");
  printf(1, "1. symlink(\"sym_target.txt\", \"sym_link1\") = %d (expected 0)\n", r);

  fd = open("sym_link1", O_RDONLY);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, sizeof(buf) - 1);
  fstat(fd, &st1);
  close(fd);
  printf(1, "   open(\"sym_link1\", O_RDONLY) followed link -> type=%d (T_FILE=2), read: \"%s\"\n",
         st1.type, buf);

  // 2. Open symbolic link with O_NOFOLLOW
  fd = open("sym_link1", O_RDONLY | O_NOFOLLOW);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, sizeof(buf) - 1);
  fstat(fd, &st1);
  close(fd);
  printf(1, "2. open(\"sym_link1\", O_RDONLY | O_NOFOLLOW) -> type=%d (T_SYMLINK=4), raw target: \"%s\"\n",
         st1.type, buf);

  // 3. Chained / Recursive symbolic links (chain3 -> chain2 -> chain1 -> sym_target.txt)
  symlink("sym_target.txt", "chain1");
  symlink("chain1", "chain2");
  symlink("chain2", "chain3");
  fd = open("chain3", O_RDONLY);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, sizeof(buf) - 1);
  close(fd);
  printf(1, "3. Chained symlinks (chain3 -> chain2 -> chain1 -> sym_target.txt) read: \"%s\"\n", buf);

  // 4. Cyclic symbolic links detection (cycleA -> cycleB -> cycleA)
  symlink("cycleB", "cycleA");
  symlink("cycleA", "cycleB");
  fd = open("cycleA", O_RDONLY);
  printf(1, "4. Cycle detection: open(\"cycleA\", O_RDONLY) on cycleA<->cycleB = %d (expected -1)\n", fd);

  // 5. Dangling symlink (target does not exist when symlink() is called)
  r = symlink("future_file.txt", "dangling_link");
  fd = open("dangling_link", O_RDONLY);
  fd2 = open("dangling_link", O_RDONLY | O_NOFOLLOW);
  if(fd2 >= 0) close(fd2);
  printf(1, "5. Dangling symlink: symlink()=%d, open(follow)=%d (expected -1), open(O_NOFOLLOW)=%d (>=0)\n",
         r, fd, fd2);

  fd = open("future_file.txt", O_CREATE | O_RDWR);
  write(fd, "Now I exist!", 12);
  close(fd);
  fd = open("dangling_link", O_RDONLY);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, sizeof(buf) - 1);
  close(fd);
  printf(1, "   After creating future_file.txt, open(\"dangling_link\", O_RDONLY) read: \"%s\"\n", buf);

  // 6. link() and unlink() operate on the symlink itself without following it
  r = link("sym_link1", "hard_to_sym");
  fd = open("hard_to_sym", O_RDONLY | O_NOFOLLOW);
  fstat(fd, &st2);
  close(fd);
  printf(1, "6. link(\"sym_link1\", \"hard_to_sym\")=%d -> hard_to_sym type=%d, ino=%d (sym_link1 ino=%d), nlink=%d\n",
         r, st2.type, st2.ino, st1.ino, st2.nlink);

  unlink("sym_link1");
  unlink("hard_to_sym");
  fd = open("sym_target.txt", O_RDONLY);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, sizeof(buf) - 1);
  close(fd);
  printf(1, "   After unlinking symlinks, sym_target.txt still intact: \"%s\"\n", buf);

  // Cleanup temporary links/files
  unlink("chain1");
  unlink("chain2");
  unlink("chain3");
  unlink("cycleA");
  unlink("cycleB");
  unlink("dangling_link");
  unlink("future_file.txt");
  unlink("sym_target.txt");

  printf(1, "=== symlink() Test Completed Successfully ===\n");
  exit();
}
