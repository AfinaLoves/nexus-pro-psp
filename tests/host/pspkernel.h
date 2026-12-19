#pragma once
#include <stdint.h>
#define PSP_O_RDONLY 1
int sceIoOpen(const char *, int, int);
int sceIoRead(int, void *, unsigned);
int sceIoClose(int);

typedef int SceUID;
#define PSP_O_WRONLY 2
#define PSP_O_CREAT 4
#define PSP_O_TRUNC 8
int sceIoWrite(int, const void *, unsigned);
int sceKernelCpuSuspendIntr(void);
void sceKernelCpuResumeIntr(int);
typedef struct { int modid; } SceModule;
SceModule *sceKernelFindModuleByName(const char *);
SceModule *sceKernelFindModuleByUID(int);
