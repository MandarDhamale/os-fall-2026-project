#include "types.h"
#include "stat.h"
#include "user.h"
#include "fcntl.h"

int
main(int argc, char *argv[])
{
  int fd, r, i;
  char buf[64];

  printf(1, "=== Part 1: lseek() System Call Test ===\n");

  unlink("lseek_demo.txt");
  fd = open("lseek_demo.txt", O_CREATE | O_RDWR);
  if(fd < 0){
    printf(1, "ERROR: open lseek_demo.txt failed\n");
    exit();
  }

  // 1. Write initial content ("Hello xv6 World", 15 bytes)
  if(write(fd, "Hello xv6 World", 15) != 15){
    printf(1, "ERROR: initial write failed\n");
    exit();
  }
  printf(1, "1. Wrote \"Hello xv6 World\" (15 bytes). Current offset = 15\n");

  // 2. Seek backward 5 bytes relative to current offset (15 - 5 = 10)
  r = lseek(fd, -5);
  memset(buf, 0, sizeof(buf));
  read(fd, buf, 5);
  printf(1, "2. lseek(fd, -5) -> new offset = %d | read 5 bytes: \"%s\" (expected \"World\")\n", r, buf);

  // 3. Seek backward 9 bytes (15 - 9 = 6) and overwrite "xv6" with "OS!"
  r = lseek(fd, -9);
  write(fd, "OS!", 3);
  lseek(fd, -9); // rewind to offset 0 (9 - 9 = 0)
  memset(buf, 0, sizeof(buf));
  read(fd, buf, 15);
  printf(1, "3. lseek(fd, -9) to offset %d & write \"OS!\" -> full text: \"%s\"\n", r, buf);

  // 4. Seek 5 bytes PAST end of file (15 + 5 = 20) to create a 5-byte hole, then write "END"
  r = lseek(fd, 5);
  write(fd, "END", 3);
  printf(1, "4. lseek(fd, +5) beyond EOF (size 15 -> offset %d) & write \"END\" (new size = 23)\n", r);

  // Rewind to beginning (23 - 23 = 0) and inspect all 23 bytes including the 5-byte zero hole
  lseek(fd, -23);
  memset(buf, 'X', sizeof(buf));
  r = read(fd, buf, 23);
  printf(1, "5. Read back %d bytes; inspecting 5-byte hole at offsets [15..19]: ", r);
  for(i = 15; i < 20; i++){
    printf(1, "0x%x ", buf[i] & 0xff);
  }
  printf(1, "(expected five 0x0 bytes)\n");
  printf(1, "   Bytes after hole at offsets [20..22]: \"%c%c%c\" (expected \"END\")\n",
         buf[20], buf[21], buf[22]);

  // 5. Error handling check: seeking before start of file (< 0) and invalid fd
  r = lseek(fd, -100);
  printf(1, "6. Error check: lseek(fd, -100) before offset 0 = %d (expected -1)\n", r);
  r = lseek(99, 0);
  printf(1, "7. Error check: lseek(99, 0) on invalid fd = %d (expected -1)\n", r);

  close(fd);
  printf(1, "=== lseek() Test Completed Successfully ===\n");
  exit();
}
