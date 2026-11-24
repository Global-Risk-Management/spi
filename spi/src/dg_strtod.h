#ifndef DG_STRTOD_H
#define DG_STRTOD_H

/****************************************************************
 *
 * The author of this software is David M. Gay.
 *
 * Copyright (c) 1991, 2000, 2001 by Lucent Technologies.
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose without fee is hereby granted, provided that this entire notice
 * is included in all copies of any software which is or includes a copy
 * or modification of this software and in all copies of the supporting
 * documentation for such software.
 *
 * THIS SOFTWARE IS BEING PROVIDED "AS IS", WITHOUT ANY EXPRESS OR IMPLIED
 * WARRANTY.  IN PARTICULAR, NEITHER THE AUTHOR NOR LUCENT MAKES ANY
 * REPRESENTATION OR WARRANTY OF ANY KIND CONCERNING THE MERCHANTABILITY
 * OF THIS SOFTWARE OR ITS FITNESS FOR ANY PARTICULAR PURPOSE.
 *
 ***************************************************************/

#ifdef __cplusplus
extern "C" {
#endif

double dg_strtod(const char *s00, char **se);

/* The two locks dg_strtod needs when called on several threads at once
   (ACQUIRE_DTOA_LOCK/FREE_DTOA_LOCK, n = 0 or 1); defined in MapReader.cpp. */
void dg_strtod_lock(int n);
void dg_strtod_unlock(int n);

#ifdef __cplusplus
}
#endif


#endif
