/* SPDX-License-Identifier: Apache-2.0
 * Read-only external SPI NAND ID probe (READ ID 0x9F only).
 * No erase/program/feature-write/array-read commands are compiled in.
 */
#ifndef PENDANT_MOMENT_NAND_PROBE_H
#define PENDANT_MOMENT_NAND_PROBE_H

#include <stdbool.h>
#include <stdint.h>

struct nand_probe_result {
	int rc;
	uint8_t rx[4][4];
	bool matched[4];
	bool consistent[4];
	int cs_rc[4];
	bool entered_bus;
	bool stopped;
	bool aux_high;
	bool bus_released;
};

void nand_probe_run(struct nand_probe_result *out);

#endif /* PENDANT_MOMENT_NAND_PROBE_H */
