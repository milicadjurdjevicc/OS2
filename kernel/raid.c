#include "raid.h"
#include <stdio.h>
#include "virtio.h"
#include "fs.h"

struct raid_info{
  enum RAID_TYPE raid_type; //odnosi se na ceo raid sistem
  int valid; //odnosi se na blok sa kog je procitana
  int destroyed; //odnosi  se na ceo sistem, ako je pozvan raid destroy
  uint blocks_per_disk; //takodje se odnosi na ceo sistem, kod raidova kod kojih j eovo bitna informacija
  struct sleeplock *lock; //za sinhronizaciju
};


#define DISK_SIZE (1<<15)
//velicina diska u bajtovima!!!
struct raid_info *sri = 0;

int repair_block(int blkn, uchar * buffer, int disk_dest) {
  //ova metoda ce   u buffer upisati ono sto    bi se dobilo rekonstrukcijom, i vratiti koliko blokova ima koji su pokvareni
  for (int i = 0; i<BSIZE;i++){
    buffer[i] = 0;
  }
  int failed = 0;
  //iterira se kroz diskove i cita taj blok i xoruje se
  for (int i = 1; i <= DISKS;i++){
    if (i == disk_dest) continue;
    struct raid_info * sri_blk = (struct raid_info*) kalloc();
    read_block(i, 0, (uchar*)sri_blk);
    if (!sri_blk->valid) {
      kfree(sri_blk);
      failed++;
      continue;
    }
    uchar * temp = kalloc();
    read_block(i, blkn, temp);
    for (int j = 0;j<BSIZE;j++){
      buffer[j]^=temp[j];
    }
    kfree(temp);
    kfree(sri_blk);
  }
  return failed;
}

//WRITE
int raid1_write(int blkn, uchar* data, struct raid_info *sri_blk){
  //ovde nema proevre jer se pre poziva ove metode vec proverilo
  uint blk = blkn%(sri->blocks_per_disk)+1; //0 je na svakom disku blok rezervisan za strukturu
  uint dsk = blkn/(sri->blocks_per_disk)+1; //0 je sistemski disk
  //provera da li je sve u dobrom opsegu
  if (dsk>DISKS/2||blk>sri->blocks_per_disk) return -1;
  //sad treba dohvatiti sri za konkretan disk
  read_block(dsk, 0, (uchar*)sri_blk);
  int notvalid = 0;
  if (sri_blk->valid){
    //upis na originalni disk
    write_block(dsk, blk, data);
  }
  else {
    notvalid++;
  }
  dsk += DISKS/2;
  read_block(dsk, 0, (uchar*)sri_blk);
  if (sri_blk->valid){
    //upis na mirrored disk
    write_block(dsk, blk, data);
  }
  else{
    notvalid++;
  }
  if(notvalid==2){
    //ako ni original ni mirror nisu validni/pokvareni su, ne moze se izvrsiti upis
    return -1;
  }
  return 0;
}

int raid0_write(int blkn, uchar* data, struct raid_info *sri_blk){
  uint blk = blkn/DISKS+1;
  uint dsk = blkn%DISKS+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -1;
  read_block(dsk, 0, (uchar*)sri_blk);
  if (sri_blk->valid){
    write_block(dsk, blk, data);
    return 0;
  }
  return -1;
}

int raid01_write(int blkn, uchar * data, struct raid_info * sri_blk){
  uint blk = blkn/(DISKS/2)+1;
  uint dsk = blkn%(DISKS/2)+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0,(uchar*)sri_blk);
  int notvalid = 0;
  if (!sri_blk->valid){
    notvalid++;
  }
  else{
    write_block(dsk, blk, data);
  }
  dsk += DISKS/2;
  read_block(dsk, 0,(uchar*)sri_blk);
  if (!sri_blk->valid){
    notvalid++;
  }
  else{
    write_block(dsk, blk, data);
  }
  if (notvalid==2){
    return -1;
  }
  return 0;
}

int raid4_write(int blkn, uchar* data, struct raid_info *sri_blk){
  uint blk = blkn/(DISKS-1)+1;
  uint dsk = blkn%(DISKS-1)+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0, (uchar*)sri_blk);
  int works = 1; //pamti da li ovaj disk radi da bi se na drugaciji nacin azurirao parity, tj preciznije dohvatala starat vrednost bloka
  if (!sri_blk->valid){works = 0;}
  read_block(DISKS, 0, (uchar*)sri_blk); //dohvata se sri parity bloka
  if (!sri_blk->valid){ //ako parity blok nije validan, ne moze se azurirati
    if (works){
      write_block(dsk, blk, data);
      return 0;
    }
    return -1;}
  //cita se stara vrednost da bi se vidilo da li uopste treba azurirattti parity tamo gde se ne razlikuju biti
  uchar * old = kalloc();
  uchar *parity = kalloc();
  read_block(dsk, blk, old);
  if (!works){
    //rekosntruise se sta ebalo da pise u tom bloku ako je pokvaren
    int  failed = repair_block(blk,old,dsk);
    //ako je broj pokvarenih veci od 0, ne moze se rekonstruisati
    if (failed>0) {
      kfree(parity);
      kfree(old);
      return -1;
    }
  }
  read_block(DISKS, blk, parity);
  for (int i = 0; i<BSIZE;i++){
    parity[i]^=old[i]^data[i];
  }
  write_block(DISKS, blk, parity);
  kfree(old);
  kfree(parity);
  if (works) {
    write_block(dsk, blk, data);
    return 0;
  }
  return -1;
}

int raid5_write(int blkn, uchar* data, struct raid_info *sri_blk){
  uint blk = blkn/(DISKS-1)+1;
  uint dsk = blkn%(DISKS-1)+1;
  uint parity_disk = (blk-1)%(DISKS)+1;
  if (dsk>=parity_disk) dsk++;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0, (uchar*)sri_blk);
  int works = 1; //pamti da li ovaj disk radi da bi se na drugaciji nacin azurirao parity, tj preciznije dohvatala starat vrednost bloka
  if (!sri_blk->valid){works = 0;}
  read_block(parity_disk, 0, (uchar*)sri_blk); //dohvata se sri parity bloka
  if (!sri_blk->valid){ //ako parity blok nije validan, ne moze se azurirati
    if (works){
      write_block(dsk, blk, data);
      return 0;
    }
    return -1;}
  //cita se stara vrednost da bi se vidilo da li uopste treba azurirattti parity tamo gde se ne razlikuju biti
  uchar * old = kalloc();
  uchar *parity = kalloc();
  read_block(dsk, blk, old);
  if (!works){
    //rekosntruise se sta ebalo da pise u tom bloku ako je pokvaren
    int  failed = repair_block(blk,old,dsk);
    //ako je broj pokvarenih veci od 0, ne moze se rekonstruisati
    if (failed>0) {
      kfree(parity);
      kfree(old);
      return -1;
    }
  }
  read_block(parity_disk, blk, parity);
  for (int i = 0; i<BSIZE;i++){
    parity[i]^=old[i]^data[i];
  }
  write_block(parity_disk, blk, parity);
  kfree(old);
  kfree(parity);
  if (works) {
    write_block(dsk, blk, data);
    return 0;
  }
  return -1;
}

//READ
int raid1_read(int blkn, uchar*data, struct raid_info *sri_blk){
  uint blk = blkn%(sri->blocks_per_disk)+1;
  uint dsk = blkn/(sri->blocks_per_disk)+1;
  if (dsk>DISKS/2||blk>sri->blocks_per_disk) return -1;
  //dohvati disk
  read_block(dsk, 0, (uchar*)sri_blk);
  if (!sri_blk->valid){
    //ako je originalni disk pokvaren
    dsk += DISKS/2;
    read_block(dsk, 0, (uchar*)sri_blk);
    if (!sri_blk->valid){
      //ako su oba diska pokvarena
      return -1;
    }
  }
  read_block(dsk, blk, data);
  return 0;
}

int raid0_read(int blkn, uchar*data, struct raid_info *sri_blk){
  uint blk = blkn/DISKS+1;
  uint dsk = blkn%DISKS+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  //dohvati blok koji se cita i za koji s eporvereava da li je validan
  read_block(dsk, 0, (uchar*)sri_blk);
  if (!sri_blk->valid){
    return -1;
  }
  read_block(dsk, blk, data);
  return 0;
}

int raid01_read(int blkn, uchar * data, struct raid_info * sri_blk){
  uint blk = blkn/(DISKS/2)+1;
  uint dsk = blkn%(DISKS/2)+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0, (uchar*)sri_blk);
  if (!sri_blk->valid){
    //ako je originalni disk pokvaren
    dsk += DISKS/2;
    read_block(dsk, 0, (uchar*)sri_blk);
    if (!sri_blk->valid){
      //ako su oba diska pokvarena
      return -1;
    }
  }
  read_block(dsk, blk, data);
  return 0;
}

int raid4_read(int blkn, uchar*data, struct raid_info *sri_blk){
  uint blk = blkn/(DISKS-1)+1;
  uint dsk = blkn%(DISKS-1)+1;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0, (uchar*)sri_blk);
  if (!sri_blk->valid) {
    //proba da se preko repair_block dohvati i rekonstruise blok koji treba da se procita
    int failed = repair_block(blk, data, dsk);
    if (failed>0) {
        return -1;
    }
    return 0;
  }
  read_block(dsk, blk, data);
  return 0;
}

int raid5_read(int blkn, uchar*data, struct raid_info *sri_blk){
  uint blk = blkn/(DISKS-1)+1;
  uint dsk = blkn%(DISKS-1)+1;
  uint parity = (blk-1)%(DISKS)+1;
  if (dsk>=parity) dsk++;
  if (dsk>DISKS||blk>sri->blocks_per_disk) return -2;
  read_block(dsk, 0, (uchar*)sri_blk);
  if (!sri_blk->valid) {
    //proba da se preko repair_block dohvati i rekonstruise blok koji treba da se procita
    int failed = repair_block(blk, data, dsk);
    if (failed>0) {
      return -1;
    }
    return 0;
  }
  read_block(dsk, blk, data);
  return 0;
}

//REPAIR
int raid1_repair(int diskn, struct raid_info *sri_blk){
  int pair;
  if (diskn>DISKS/2){
    //racunam koji kopija ovog koji se pokvario
    pair = diskn - DISKS/2;
  }
  else{
    pair = diskn + DISKS/2;
  }
  read_block(pair, 0,(uchar*)sri_blk);
  if (sri_blk->valid){
    //ako i kopija nije pokvarena, moze se restaurirati
    for(int i = 1;i <BSIZE; i++){ //kopira sadrzaj validnog bloka u popravljeni
      void * buffer = kalloc();
      read_block(pair, i, buffer);
      write_block(diskn, i, buffer);
      kfree(buffer);
    }
  }
  return 0;
}

int raid01_repair(int diskn, struct raid_info * sri_blk){
  return raid1_repair(diskn, sri_blk);
}

int raid4_repair(int diskn){
  uchar * new  = kalloc();
  uchar * buffer = kalloc();
  for (int j = 1; j<sri->blocks_per_disk; j++){
    for (int i = 0; i < BSIZE; i++){
      new [i] = 0;
    }
    //pozvace repair_block koja ce da generise sta bi bilo restaurirano i reci koji broj diskova je pokvaren, pa ako je broj pokvarenih manji od 0, moze da se popravi disk i vrati na staro stanje
    int failed = repair_block(j, new, diskn);
    if (failed>0) {
      kfree(buffer);
      kfree(new);
      return -1;
    }
    write_block(diskn, j, new);
  }
  kfree(buffer);
  kfree(new);
  return 0;
}

int raid5_repair(int diskn){
  return raid4_repair(diskn);
}

//INFO
void raid1_info(uint* blkn, uint* blks, uint* diskn){
  *blkn = sri->blocks_per_disk * DISKS/2;
  *blks = BSIZE;
  *diskn = DISKS/2*2;
}

void raid0_info(uint* blkn, uint* blks, uint* diskn){
  *blkn = sri->blocks_per_disk * DISKS;
  *blks = BSIZE;
  *diskn = DISKS;
}

void raid01_info(uint* blkn, uint* blks, uint * diskn){
  *blkn = sri->blocks_per_disk * DISKS/2;
  *blks = BSIZE;
  *diskn = DISKS/2*2;
}

void raid4_info(uint* blkn, uint* blks, uint* diskn){
  *blkn = sri->blocks_per_disk * (DISKS-1);
  *blks = BSIZE;
  *diskn = DISKS-1;
}

void raid5_info(uint * blkn, uint * blks, uint*  diskn){
  return raid4_info(blkn, blks, diskn);
}

//GENERAL
int raid_init(enum RAID_TYPE raid){
  //ako nema diskova, ne moze nista ni da se radi sa raidom
  if (DISKS<1) return -1;
  printf("Iniicijalizacija %d\n", raid);
  //ako je dohvacena struktura sri ucitana i nije unistena
  if (sri!=0) {
    return 0;
  }
  //ako ima uslova da se inicijalizuje
  sri = kalloc();
  sri->raid_type = raid;
  sri->valid = 1;
  sri->blocks_per_disk = DISK_SIZE /BSIZE-1;
  sri->destroyed = 0;
  sri->lock= (struct sleeplock *) kalloc();
  initsleeplock(sri->lock, "my_lock");
  uchar* data  = (uchar*) kalloc();//alociraj blok i svuda upisi 0
  for (int j = 0; j<BSIZE;j++){
  	data[j] = 0;
  }
  for (int i = 1;i<=DISKS;i++){
    //na prvi blok postavi strukturu sri
    write_block(i, 0, (uchar*)sri);
    //u sve ostale blokove upisi sve nule
    for (int j = 1; j< sri->blocks_per_disk;j++){
      write_block(i, j, data);
    }
  }
  kfree(data);
  return 0;
}

int raid_read(int blkn, uchar*data){
  printf("citanje bloka %d\n", blkn);
  if (DISKS<1) return -1;
  if (sri == 0 || sri->destroyed) {
    return -2;
  }
  acquiresleep(sri->lock);
  struct raid_info * sri_blk = kalloc();
  int ret;
  switch(sri->raid_type){
    case (0): {//0
      ret = raid0_read(blkn, data, sri_blk);
      break;
     }
     case(1):{//1
       ret = raid1_read(blkn, data, sri_blk);
       break;
     }
     case(2):{//01
       ret  = raid01_read(blkn, data, sri_blk);
       break;
     }
     case(3):{
       ret = raid4_read(blkn, data, sri_blk);
       break;
     }//4
     case(4):{
     ret = raid5_read(blkn, data, sri_blk);
     }//5
  }
  kfree(sri_blk);
  releasesleep(sri->lock);
  return ret;
}

int raid_write(int blkn, uchar*data){
  printf("pisanje u blok %d\n", blkn);
  if (DISKS<1) return -1;
  if (sri==0||sri->destroyed) {
    return -2;}
  acquiresleep(sri->lock);
  int ret;
  struct raid_info * sri_blk = kalloc();
  switch (sri->raid_type){
     case (0): {
      ret = raid0_write(blkn, data, sri_blk);
      break;
     }
     case(1):{
       ret = raid1_write(blkn, data, sri_blk);
       break;
     }
     case(2):{//01
       ret = raid01_write(blkn, data, sri_blk);
       break;
     }
     case(3):{
       ret = raid4_write(blkn, data, sri_blk);
       break;
     }//4
     case(4):{
      ret = raid5_write(blkn, data, sri_blk);
     }//5
  }
  kfree(sri_blk);
  releasesleep(sri->lock);
  return ret;
}

int raid_disk_fail(int diskn){
  printf("\ndisk se pokvario %d\n", diskn);
  if (diskn>DISKS||diskn==0||DISKS==0) return -1;
  if (sri == 0||sri->destroyed) {
    return -2;
  }
  acquiresleep(sri->lock);
  struct raid_info *sri_blk = kalloc();
  read_block(diskn, 0, (uchar*)sri);
  //ako je vec bio pokvaren
  if (sri_blk->valid  == 0){
    kfree(sri_blk);
    return -2;
  }
  sri_blk->valid = 0;
  //upisi sad na disk koji  je pokvaren
  write_block(diskn, 0, (uchar*)sri_blk);
  kfree(sri_blk);
  releasesleep(sri->lock);
  return 0;
}

int raid_disk_repaired(int diskn){
  printf("\ndisk se popravlja\n");
  if (DISKS<1||diskn==0||DISKS == 0) return -1;
  if (sri==0||sri->destroyed) {
    return -2;
  }
  acquiresleep(sri->lock);
  struct raid_info * sri_blk = kalloc();
  read_block(diskn, 0, (uchar*)sri_blk);
  //ako nije bio pokvaren disk za koji je pozvana funkcija
  if (sri_blk->valid==1) {
    kfree(sri_blk);
    return 0;
  }
  sri_blk->valid= 1;
  //upisi ovo nazad na disk koji je popravljen
  write_block(diskn, 0, (uchar*)sri_blk);
  int ret;
  switch (sri->raid_type){
    case (0): {break;} //raid 0 nema nacin za restaurairanje
    case(1):{
       ret = raid1_repair(diskn, sri_blk);
       break;
     }
     case(2):{
       ret = raid01_repair(diskn, sri_blk);
       break;
     }
     case(3):{
       ret = raid4_repair(diskn);
       break;
     }//4
     case(4): {
      ret = raid5_repair(diskn);
    }//5
  }
  printf("disk se popravio\n");
  kfree(sri_blk);
  releasesleep(sri->lock);
  return ret;
}

int raid_info(uint* blkn, uint* blks, uint* diskn){
  printf("informacije\n");
  read_block(1, 0, (uchar*)sri);
  if (sri==0||sri->destroyed) {
    //nije inicijalizovan raid ilije unisten
    return -2;
  }
  acquiresleep(sri->lock);
  switch (sri->raid_type){
    case (0): {
      raid0_info(blkn, blks, diskn);
      break;
    }
    case(1):{
       raid1_info(blkn, blks, diskn);
       break;
    }
    case(2):{
      raid01_info(blkn, blks, diskn);
      break;
    }//01
    case(3):{
      raid4_info(blkn, blks, diskn);
      break;
    }//4
    case(4): {
      raid5_info(blkn, blks, diskn);
    }//5
  }
  releasesleep(sri->lock);
  return 0;
}

int raid_destroy(){
  printf("raid se unistava\n");
  if (sri == 0||sri->destroyed == 1) return 0;
  acquiresleep(sri->lock);
  releasesleep(sri->lock);
  kfree(sri->lock);
  kfree(sri);
  sri->destroyed = 1;
  sri = 0;
  return 0;
}