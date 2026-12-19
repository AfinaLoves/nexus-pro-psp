/* CFW imports verified against PSP-Archive/ARK-4
 * libs/SystemCtrlForKernel/SystemCtrlForKernel.S */
#include <pspimport.s>
.set noreorder
IMPORT_START "SystemCtrlForKernel",0x00090000
IMPORT_FUNC "SystemCtrlForKernel",0x159AF5CC,sctrlHENFindFunction
#ifndef NEXUS_WAIFUFX
IMPORT_FUNC "SystemCtrlForKernel",0xF988C1DC,sctrlHENPatchSyscall
IMPORT_FUNC "SystemCtrlForKernel",0xABA7F1B0,sctrlKernelLoadExecVSHMs2
IMPORT_FUNC "SystemCtrlForKernel",0xAF22D576,sctrlKernelLoadExecVSHEf2
#endif
