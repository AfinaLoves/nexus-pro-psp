#pragma once
#include "pspkernel.h"
typedef struct { unsigned st_mode; } SceIoStat;
typedef struct { SceIoStat d_stat; char d_name[256]; } SceIoDirent;
#define FIO_S_ISDIR(n) ((n)&0x1000)
int sceIoDopen(const char *);
int sceIoDread(int, SceIoDirent *);
int sceIoDclose(int);
int sceIoGetstat(const char *, SceIoStat *);

int sceIoRemove(const char *);
int sceIoRename(const char *,const char *);
