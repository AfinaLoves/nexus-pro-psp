/* ***** BEGIN LICENSE BLOCK ***** 
 * Version: RCSL 1.0/RPSL 1.0 
 *  
 * Portions Copyright (c) 1995-2002 RealNetworks, Inc. All Rights Reserved. 
 *      
 * The contents of this file, and the files included with this file, are 
 * subject to the current version of the RealNetworks Public Source License 
 * Version 1.0 (the "RPSL") available at 
 * http://www.helixcommunity.org/content/rpsl unless you have licensed 
 * the file under the RealNetworks Community Source License Version 1.0 
 * (the "RCSL") available at http://www.helixcommunity.org/content/rcsl, 
 * in which case the RCSL will apply. You may also obtain the license terms 
 * directly from RealNetworks.  You may not use this file except in 
 * compliance with the RPSL or, if you have a valid RCSL with RealNetworks 
 * applicable to this file, the RCSL.  Please see the applicable RPSL or 
 * RCSL for the rights, obligations and limitations governing use of the 
 * contents of the file.  
 *  
 * This file is part of the Helix DNA Technology. RealNetworks is the 
 * developer of the Original Code and owns the copyrights in the portions 
 * it created. 
 *  
 * This file, and the files included with this file, is distributed and made 
 * available on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER 
 * EXPRESS OR IMPLIED, AND REALNETWORKS HEREBY DISCLAIMS ALL SUCH WARRANTIES, 
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY, FITNESS 
 * FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR NON-INFRINGEMENT. 
 * 
 * Technology Compatibility Kit Test Suite(s) Location: 
 *    http://www.helixcommunity.org/content/tck 
 * 
 * Contributor(s): 
 *  
 * ***** END LICENSE BLOCK ***** */ 

/**************************************************************************************
 * Fixed-point MP3 decoder
 * Jon Recker (jrecker@real.com), Ken Cooke (kenc@real.com)
 * June 2003
 *
 * buffers.c - allocation and freeing of internal MP3 decoder buffers
 *
 * All memory allocation for the codec is done in this file, so if you don't want 
 *  to use other the  helix_malloc() and helix_free() for heap management this is 
 *  the only file you'll need to change.
 **************************************************************************************/

#include <stddef.h>
#include <string.h>
#include "coder.h"

typedef struct {
	MP3DecInfo      dec;
	FrameHeader     fh;
	SideInfo        si;
	ScaleFactorInfo sfi;
	HuffmanInfo     hi;
	DequantInfo     di;
	IMDCTInfo       mi;
	SubbandInfo     sbi;
} HelixMp3Workspace;

size_t MP3DecoderMemSize(void)
{
	return sizeof(HelixMp3Workspace);
}

HMP3Decoder MP3InitDecoderInPlace(void *mem, size_t mem_bytes)
{
	if (!mem || mem_bytes < sizeof(HelixMp3Workspace))
		return 0;

	memset(mem, 0, sizeof(HelixMp3Workspace));
	HelixMp3Workspace *ws = (HelixMp3Workspace *)mem;
	MP3DecInfo *mp3DecInfo = &ws->dec;

	mp3DecInfo->FrameHeaderPS     = (void *)&ws->fh;
	mp3DecInfo->SideInfoPS        = (void *)&ws->si;
	mp3DecInfo->ScaleFactorInfoPS = (void *)&ws->sfi;
	mp3DecInfo->HuffmanInfoPS     = (void *)&ws->hi;
	mp3DecInfo->DequantInfoPS     = (void *)&ws->di;
	mp3DecInfo->IMDCTInfoPS       = (void *)&ws->mi;
	mp3DecInfo->SubbandInfoPS     = (void *)&ws->sbi;

	return (HMP3Decoder)mp3DecInfo;
}

MP3DecInfo *AllocateBuffers(void)
{
	return 0; /* Use MP3InitDecoderInPlace() for zero-malloc kernel safety */
}

void FreeBuffers(MP3DecInfo *mp3DecInfo)
{
	(void)mp3DecInfo;
}
