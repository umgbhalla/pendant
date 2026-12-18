#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

extern const uint8_t net_image_start[];
extern const uint8_t net_image_end[];

/* nRF5340 app-core fixed registers/addresses */
#define PCD_CMD_ADDR                 0x20000000U
#define SPU_EXTDOMAIN0_PERM_ADDR     0x50003440U
#define SPU_RAMREGION0_PERM_ADDR     0x50003700U
#define RESET_NETWORK_FORCEOFF_ADDR  0x50005614U
#define NET_IPC_MAGIC_ADDR           0x2007EFF0U
#define NET_IPC_COUNT_ADDR           0x2007EFF4U
#define NET_IPC_MAGIC                0x4e455431U /* "NET1" */

#define PCD_CMD_MAGIC_COPY           0xb5b4b3b6U
#define PCD_CMD_MAGIC_DONE           0xf103ce5dU
#define PCD_CMD_MAGIC_FAIL           0x25bafc15U
#define PCD_NET_APP_OFFSET           0x00008800U

struct pcd_cmd_raw {
	uint32_t magic;
	uint32_t data;
	uint32_t len;
	uint32_t offset;
};

/* RAM staging buffer for the net-core image; PCD source must be in app SRAM.
 * 128 KiB covers the B0N-signed HCI controller image (126,236 B). The shared
 * SRAM liveness heartbeat lives at 0x2007EFF0 (outside the OpenAMP vrings). */
static uint8_t net_stage[128U * 1024U] __aligned(4);

static inline volatile uint32_t *reg32(uint32_t addr)
{
	return (volatile uint32_t *)(uintptr_t)addr;
}

static inline volatile struct pcd_cmd_raw *pcd_cmd(void)
{
	return (volatile struct pcd_cmd_raw *)(uintptr_t)PCD_CMD_ADDR;
}

static int net_flash_embedded(bool restart)
{
	size_t len = (size_t)(net_image_end - net_image_start);
	volatile struct pcd_cmd_raw *pcd = pcd_cmd();

	if (len == 0 || len > sizeof(net_stage)) {
		return -EINVAL;
	}

	memcpy(net_stage, net_image_start, len);

	*reg32(SPU_EXTDOMAIN0_PERM_ADDR) = 0x10U; /* SECATTR=Secure */
	*reg32(SPU_RAMREGION0_PERM_ADDR) = 0x17U; /* Secure RWX, unlocked */

	/* Clear observable IPC heartbeat before restarting the net core. */
	*reg32(NET_IPC_MAGIC_ADDR) = 0;
	*reg32(NET_IPC_COUNT_ADDR) = 0;

	/* Hold net core off while programming the PCD command block. */
	*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 1U;
	k_busy_wait(100);

	pcd->magic = PCD_CMD_MAGIC_COPY;
	pcd->data = (uint32_t)(uintptr_t)net_stage;
	pcd->len = (uint32_t)len;
	pcd->offset = PCD_NET_APP_OFFSET;

	/* Release FORCEOFF: stock B0N validates and copies PCD data to net flash. */
	*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 0U;

	uint32_t status = 0;
	for (int i = 0; i < 20000; i++) {
		status = pcd->magic;
		if (status == PCD_CMD_MAGIC_DONE || status == PCD_CMD_MAGIC_FAIL) {
			break;
		}
		k_sleep(K_MSEC(1));
	}

	if (status != PCD_CMD_MAGIC_DONE) {
		return -EIO;
	}

	if (restart) {
		/* Restart net core so B0N leaves the copy loop and boots the new app. */
		*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 1U;
		k_busy_wait(100);
		*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 0U;
		k_sleep(K_MSEC(250));
	}

	return 0;
}

void net_core_init(void)
{
	/* Match stock app boot: let net-core bus accesses be Secure, keep PCD
	 * RAM region unlocked/RWX, then release FORCEOFF so B0N boots our net app.
	 */
	*reg32(SPU_EXTDOMAIN0_PERM_ADDR) = 0x10U;
	*reg32(SPU_RAMREGION0_PERM_ADDR) = 0x17U;
	*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 1U;
	k_busy_wait(100);
	/* PCD block lives in app SRAM at 0x20000000 (also used by our loader
	 * before app start). Clear it so B0N takes the default boot path.
	 */
	volatile struct pcd_cmd_raw *pcd = pcd_cmd();
	pcd->magic = 0;
	pcd->data = 0;
	pcd->len = 0;
	pcd->offset = 0;
	*reg32(NET_IPC_MAGIC_ADDR) = 0;
	*reg32(NET_IPC_COUNT_ADDR) = 0;
	*reg32(RESET_NETWORK_FORCEOFF_ADDR) = 0U;

	uint32_t magic = 0;

	for (int i = 0; i < 200; i++) {
		k_sleep(K_MSEC(10));
		magic = *reg32(NET_IPC_MAGIC_ADDR);
		if (magic == NET_IPC_MAGIC) {
			return;
		}
	}

	/* Recovery policy: no NET1 heartbeat after boot -> reflash embedded own
	 * net-core image through stock B0N PCD and restart net core.
	 */
	printk("PENDANT_OWN_APP: net heartbeat missing (0x%08x), reflashing own net image\n",
	       magic);
	if (net_flash_embedded(true) == 0) {
		for (int i = 0; i < 200; i++) {
			k_sleep(K_MSEC(10));
			if (*reg32(NET_IPC_MAGIC_ADDR) == NET_IPC_MAGIC) {
				printk("PENDANT_OWN_APP: net image recovery OK\n");
				return;
			}
		}
	}
	printk("PENDANT_OWN_APP: net image recovery failed\n");
}

static int cmd_netupdate(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	size_t len = (size_t)(net_image_end - net_image_start);
	volatile struct pcd_cmd_raw *pcd = pcd_cmd();
	int rc = net_flash_embedded(true);

	shell_print(sh,
		    "netupdate: %zu B staged at 0x%08x; pcd magic=0x%08x offset=0x%x rc=%d",
		    len, (uint32_t)(uintptr_t)net_stage, pcd->magic, pcd->offset, rc);
	if (rc != 0) {
		shell_error(sh, "netupdate failed: rc=%d", rc);
		return rc;
	}

	uint32_t magic = *reg32(NET_IPC_MAGIC_ADDR);
	uint32_t count = *reg32(NET_IPC_COUNT_ADDR);

	shell_print(sh, "netupdate done; net ipc magic=0x%08x count=%u", magic, count);
	return 0;
}

static int cmd_netstatus(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	volatile struct pcd_cmd_raw *pcd = pcd_cmd();
	uint32_t magic = *reg32(NET_IPC_MAGIC_ADDR);
	uint32_t count = *reg32(NET_IPC_COUNT_ADDR);

	shell_print(sh,
		    "net ipc magic=0x%08x (%s) count=%u; pcd=0x%08x; extdomain=0x%08x",
		    magic, (magic == NET_IPC_MAGIC) ? "NET1" : "none", count,
		    pcd->magic, *reg32(SPU_EXTDOMAIN0_PERM_ADDR));
	return 0;
}

SHELL_CMD_REGISTER(netupdate, NULL,
		   "Flash embedded own net-core image via PCD and restart net core",
		   cmd_netupdate);
SHELL_CMD_REGISTER(netstatus, NULL,
		   "Show net-core IPC heartbeat and PCD/SPU status",
		   cmd_netstatus);
