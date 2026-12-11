/** Warm-reboot record shared by freestanding Linux stager and UEFI. */
#ifndef EXYNOS_RAM_STAGE_PROTOCOL_H_
#define EXYNOS_RAM_STAGE_PROTOCOL_H_
#pragma pack(1)
typedef struct {
  unsigned char Magic[8];
  unsigned int Version;
  unsigned int Size;
  unsigned long long DiskPhysical;
  unsigned long long DiskSize;
  unsigned int DiskCrc;
  unsigned int HeaderCrc;
  unsigned long long HeapPhysical;
  unsigned long long HeapSize;
  unsigned int HeapFirstCrc;
  unsigned int HeapLastCrc;
  unsigned long long Generation;
  unsigned long long Reserved;
} RAM_STAGE_RECORD;
#pragma pack()
#define RAM_STAGE_HIGH_BASE 0x880000000ULL
#define RAM_STAGE_HIGH_END  0x900000000ULL
#define RAM_STAGE_REPORT_GUID {0x4f3d48c1,0xc0d9,0x4b12,{0xa6,0x99,0x29,0x7e,0x28,0xf4,0x12,0x5d}}
typedef struct {
  unsigned long long HeaderStatus;
  unsigned long long DiskStatus;
  unsigned long long HeapStatus;
  unsigned long long Reserved;
  RAM_STAGE_RECORD Record;
} RAM_STAGE_REPORT;
static inline int RamStageRangeValid(unsigned long long Base,unsigned long long Size) {
  return Base >= RAM_STAGE_HIGH_BASE && Base < RAM_STAGE_HIGH_END &&
         Size != 0 && Size <= RAM_STAGE_HIGH_END - Base &&
         Base % 4096 == 0 && Size % 4096 == 0;
}
static inline int RamStageRecordBoundsValid(const RAM_STAGE_RECORD *R) {
  return R->Version == 2 && R->Size == sizeof(*R) && R->Reserved == 0 &&
         R->DiskSize >= 1024*1024 && R->DiskSize <= 512ULL*1024*1024 &&
         R->HeapSize >= 512ULL*1024*1024 && R->HeapSize <= 1024ULL*1024*1024 &&
         RamStageRangeValid(R->DiskPhysical,R->DiskSize) &&
         RamStageRangeValid(R->HeapPhysical,R->HeapSize) &&
         R->DiskPhysical + R->DiskSize <= R->HeapPhysical;
}
#endif
