#ifndef MOCK_KERNEL_H
#define MOCK_KERNEL_H
#include <stdint.h>
typedef uint32_t u32;
typedef int SceUID;
#define PSP_SMEM_Low 0
SceUID sceKernelAllocPartitionMemory(int,const char *,int,unsigned,void *);
void *sceKernelGetBlockHeadAddr(SceUID);
int sceKernelFreePartitionMemory(SceUID);
int sceKernelCpuSuspendIntr(void);
void sceKernelCpuResumeIntr(int);
uint32_t sceKernelGetSystemTimeLow(void);
void sceKernelDelayThread(unsigned);
void sceKernelDcacheWritebackInvalidateRange(void *,unsigned);
void sceKernelDcacheInvalidateRange(void *,unsigned);
void sceKernelDcacheWritebackRange(void *,unsigned);
void sceKernelDcacheWritebackInvalidateAll(void);
void sceKernelIcacheInvalidateAll(void);
#endif
