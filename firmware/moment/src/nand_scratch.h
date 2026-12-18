/* SPDX-License-Identifier: Apache-2.0
 * Compile-time-gated single-block NAND scratch diagnostic.
 *
 * The implementation is only built when both PENDANT_NAND_SCRATCH_CS (1 or 3)
 * and PENDANT_NAND_SCRATCH_BLOCK (0..2047) are defined. This header exposes a
 * small hook so the capture path can refuse new sessions while scratch owns the
 * shared NAND bus.
 */
#ifndef PENDANT_MOMENT_NAND_SCRATCH_H
#define PENDANT_MOMENT_NAND_SCRATCH_H

#include <stdbool.h>

#if defined(PENDANT_NAND_SCRATCH_BLOCK) && defined(PENDANT_NAND_SCRATCH_CS)
/* True while the diagnostic owns the NAND bus (set before bus entry, cleared
 * only after safe bus leave and buffer wipe). */
bool pendant_nand_scratch_active(void);
#endif

#endif /* PENDANT_MOMENT_NAND_SCRATCH_H */
