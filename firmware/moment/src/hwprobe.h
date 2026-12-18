/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_MOMENT_HWPROBE_H
#define PENDANT_MOMENT_HWPROBE_H

#include <stdbool.h>
#include <zephyr/shell/shell.h>

int hwprobe_init(void);
int hwprobe_read_button(bool *pressed);
void hwprobe_report(struct shell *sh);

#endif /* PENDANT_MOMENT_HWPROBE_H */
