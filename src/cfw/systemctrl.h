#pragma once
#include <stdint.h>
struct SceKernelLoadExecVSHParam;
uint32_t sctrlHENFindFunction(const char *, const char *, uint32_t);
void sctrlHENPatchSyscall(void *, void *);
int sctrlKernelLoadExecVSHMs2(const char *, struct SceKernelLoadExecVSHParam *);
int sctrlKernelLoadExecVSHEf2(const char *, struct SceKernelLoadExecVSHParam *);
