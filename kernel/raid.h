#include "types.h"
enum RAID_TYPE {RAID0, RAID1, RAID0_1, RAID4, RAID5};
//char *RAID_NAME = ["RAID0", "RAID1", "RAID0_1", "RAID4", "RAID5"];

int raid_init(enum RAID_TYPE raid);
int raid_read(int blkn, uchar*data);
int raid_write(int blkn, uchar*data);
int raid_disk_fail(int diskn);
int raid_disk_repaired(int diskn);
int raid_info(uint* blkn, uint* blks, uint* diskn);
int raid_destroy();



void            write_block(int diskn, int blockno, uchar* data);
void            read_block(int diskn, int blockno, uchar* data);

void*           kalloc(void);
void            kfree(void *);

struct sleeplock;

void            acquiresleep(struct sleeplock*);
void            releasesleep(struct sleeplock*);
int             holdingsleep(struct sleeplock*);
void            initsleeplock(struct sleeplock*, char*);
