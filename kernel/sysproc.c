#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "raid.h"
#include "fs.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return wait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int n;

  argint(0, &n);
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kill(pid);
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

uint64
sys_init_raid(void){
  int raid;
  argint(0, &raid);
  return raid_init(raid);
}
uint64
sys_read_raid(void){
  int blkn;
  uint64 data = 0;
  argint(0, &blkn);
  argaddr(1, &data);
  //ovde se pravi privremeni buffer, da se ne bi tamo petljalo sa tabelom stranica
  char * buffer = (char*) kalloc();
  int ret  = raid_read(blkn, (uchar*)buffer);
  if (ret == 0){
    ret = copyout(myproc()->pagetable, data, buffer, BSIZE);
  }
  kfree(buffer);
  return ret;
}
uint64
sys_write_raid(void){
  int blkn;
  uint64 data = 0;
  argint(0, &blkn);
  argaddr(1, &data);
  uchar * buffer = kalloc();
  int ret = copyin(myproc()->pagetable, (char*)buffer, data, BSIZE);
  if (ret == 0){
    ret = raid_write(blkn, buffer);
  }
  kfree(buffer);
  return ret;
}
uint64
sys_disk_fail_raid(void){
  int diskn;
  argint(0, &diskn);
  return raid_disk_fail(diskn);
}
uint64
sys_disk_repaired_raid(void){
  int diskn;
  argint(0, &diskn);
  return raid_disk_repaired(diskn);
}
uint64
sys_info_raid(void){
  uint64 blkn = 0;
  uint64 blks = 0;
  uint64 diskn = 0;
  argaddr(0, &blkn);
  argaddr(1, &blks);
  argaddr(2, &diskn);
  uint * disk_address = (uint*) kalloc();
  uint * diskn_addr = (uint*) disk_address;
  uint * blkn_addr = (uint*) disk_address+1;
  uint * blks_addr = (uint*) disk_address+2;
  int ret = raid_info((uint*)blkn_addr, blks_addr, diskn_addr);
  copyout(myproc()->pagetable, blkn, (char*)blkn_addr, sizeof(uint));
  copyout(myproc()->pagetable, blks, (char*)blks_addr, sizeof(uint));
  copyout(myproc()->pagetable, diskn,(char*)diskn_addr, sizeof(uint));
  kfree(disk_address);
  return ret;
}
uint64
sys_destroy_raid(void){
  return raid_destroy();
}
