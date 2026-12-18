/* SPDX-License-Identifier: Apache-2.0
 * Read-only external SPI NAND probe: READ ID 0x9F + Micron unique-ID page.
 * No array erase/program/load commands exist. Unique-ID page access uses a
 * temporary feature-register B0=0x40 switch that is restored to the exact
 * initial value and readback-verified before returning.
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
	uint8_t uid[4][16];
	bool uid_ok[4];
	uint8_t uid_copy[4];
	int uid_rc[4];
	bool uid_restored[4];
	int uid_distinct_cs1_cs3; /* 1 distinct, 0 same, -1 unknown */
	bool entered_bus;
	bool stopped;
	bool aux_high;
	bool bus_released;
};

void nand_probe_run(struct nand_probe_result *out);

#endif /* PENDANT_MOMENT_NAND_PROBE_H */
