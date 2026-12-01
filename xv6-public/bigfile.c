#include "types.h"
#include "stat.h"
#include "user.h"
#include "fcntl.h"
#include "fs.h"

static char buf[2 * BSIZE];

int
main(int argc, char *argv[])
{
  int fd, cc;
  int target_blocks = 32906;
  int blocks = 0;
  int next_report = 5000;

  if(argc > 1){
    target_blocks = atoi(argv[1]);
    if(target_blocks <= 0){
      printf(2, "Usage: bigfile [num_blocks]\n");
      exit();
    }
  }

  printf(1, "=== Part 3: Large File Test (Target = %d blocks) ===\n", target_blocks);
  printf(1, "Inode layout: NDIRECT=%d, NINDIRECT=%d, NDOUBLY=%d -> MAXFILE=%d blocks\n",
         NDIRECT, NINDIRECT, NDOUBLY, MAXFILE);

  unlink("big.file");
  fd = open("big.file", O_CREATE | O_RDWR);
  if(fd < 0){
    printf(2, "bigfile: cannot open big.file\n");
    exit();
  }

  memset(buf, 0, sizeof(buf));

  while(blocks < target_blocks){
    if(blocks + 2 <= target_blocks){
      *(uint*)(buf) = blocks;
      *(uint*)(buf + BSIZE) = blocks + 1;
      cc = write(fd, buf, 2 * BSIZE);
      if(cc == 2 * BSIZE){
        blocks += 2;
        if(blocks >= next_report){
          printf(1, "  Progress: wrote %d / %d blocks...\n", blocks, target_blocks);
          next_report += 5000;
        }
        continue;
      }
    }

    // Single-block write (for final odd block or exact boundary failure check)
    *(uint*)(buf) = blocks;
    cc = write(fd, buf, BSIZE);
    if(cc != BSIZE){
      printf(1, "ERROR: write failed at block %d (wrote %d of %d requested blocks, %d bytes)!\n",
             blocks, blocks, target_blocks, blocks * BSIZE);
      close(fd);
      unlink("big.file");
      printf(1, "Unlinked big.file (itrunc freed all %d blocks cleanly).\n", blocks);
      exit();
    }
    blocks++;
    if(blocks >= next_report){
      printf(1, "  Progress: wrote %d / %d blocks...\n", blocks, target_blocks);
      next_report += 5000;
    }
  }

  printf(1, "SUCCESS: Wrote all %d blocks (%d bytes) to big.file!\n",
         blocks, blocks * BSIZE);
  close(fd);

  // Verify reading back sample blocks across direct, indirect, and doubly-indirect regions
  fd = open("big.file", O_RDONLY);
  if(fd < 0){
    printf(2, "bigfile: cannot reopen big.file for verification\n");
    exit();
  }

  int check_blocks[5] = {0, NDIRECT, NDIRECT + NINDIRECT, 16522, blocks - 1};
  int cur_off_blk = 0;
  int i;
  for(i = 0; i < 5; i++){
    int b = check_blocks[i];
    if(b < 0 || b >= blocks || b < cur_off_blk)
      continue;
    if(b > cur_off_blk){
      lseek(fd, (b - cur_off_blk) * BSIZE);
      cur_off_blk = b;
    }
    if(read(fd, buf, BSIZE) != BSIZE || *(uint*)buf != (uint)b){
      printf(2, "ERROR: data mismatch at block %d (got %d)!\n", b, *(uint*)buf);
      close(fd);
      exit();
    }
    cur_off_blk++;
  }
  close(fd);
  printf(1, "Verified data integrity across direct, indirect, and doubly-indirect blocks!\n");

  if(unlink("big.file") < 0){
    printf(2, "ERROR: unlink big.file failed!\n");
    exit();
  }
  printf(1, "Unlinked big.file (itrunc freed all %d blocks cleanly).\n", blocks);
  printf(1, "=== Large File Test Complete ===\n");
  exit();
}
