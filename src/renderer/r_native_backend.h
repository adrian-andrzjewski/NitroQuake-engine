/* SPDX-License-Identifier: GPL-2.0-or-later
 * Compile-time backend selection for the shared native frame frontend.
 * The development Glide binding retains its original ABI and generated code;
 * the owned binding includes only engine-internal first-party declarations.
 */
#ifndef R_NATIVE_BACKEND_H
#define R_NATIVE_BACKEND_H
#ifdef NQ_DOS_SST1
#include "r_native_sst_backend.h"
#include "r_native_sst_frame_bindings.h"
#else
#include <glide.h>
#include <sst1init.h>
#endif
#endif
