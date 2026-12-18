/* SPDX-License-Identifier: Apache-2.0
 * BLE GATT telemetry service for the clean power-monitor firmware.
 *
 * Services:
 *   standard Battery Service 0x180F / Battery Level 0x2A19 (read + notify)
 *   custom telemetry service 632de010-... / characteristic 632de011-...
 *       (read + notify, 32-byte little-endian telemetry packet)
 *
 * Uses the same fixed random static address and slow advertising interval to
 * keep the idle radio cheap while still discoverable on demand.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/debug/cpu_load.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include "battery.h"
#include "ble_telemetry.h"
#include "led.h"

#define TELEMETRY_SVC_UUID_VAL \
	BT_UUID_128_ENCODE(0x632de010, 0x604c, 0x446b, 0xa80f, 0x7963e950f3fb)
#define TELEMETRY_CHR_UUID_VAL \
	BT_UUID_128_ENCODE(0x632de011, 0x604c, 0x446b, 0xa80f, 0x7963e950f3fb)
#define TELEMETRY_CTRL_UUID_VAL \
	BT_UUID_128_ENCODE(0x632de012, 0x604c, 0x446b, 0xa80f, 0x7963e950f3fb)

#define NET_IPC_COUNT_ADDR 0x2007EFF4U

static const struct bt_uuid_128 telemetry_svc_uuid =
	BT_UUID_INIT_128(TELEMETRY_SVC_UUID_VAL);
static const struct bt_uuid_128 telemetry_chr_uuid =
	BT_UUID_INIT_128(TELEMETRY_CHR_UUID_VAL);
static const struct bt_uuid_128 telemetry_ctrl_uuid =
	BT_UUID_INIT_128(TELEMETRY_CTRL_UUID_VAL);
static const struct bt_uuid_16 bas_svc_uuid = BT_UUID_INIT_16(0x180F);
static const struct bt_uuid_16 bas_level_uuid = BT_UUID_INIT_16(0x2A19);

static struct bt_conn *active_conn;
static bool ble_ready;
static bool telemetry_subscribed;
static bool bas_subscribed;
static int adv_rc = -1;
static int last_notify_rc;
static unsigned int notify_count;
static char ble_addr_str[18] = "?";
static uint8_t last_packet[PENDANT_TELEMETRY_PKT_LEN];
static uint16_t last_packet_len;
static uint16_t last_cpu_load;
static uint32_t last_net_hb;

static void put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xFFU);
	p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFU);
	p[1] = (uint8_t)((v >> 8) & 0xFFU);
	p[2] = (uint8_t)((v >> 16) & 0xFFU);
	p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void put_le64(uint8_t *p, uint64_t v)
{
	put_le32(p, (uint32_t)v);
	put_le32(p + 4, (uint32_t)(v >> 32));
}

void ble_telemetry_pack(const struct battery_sample *s,
			uint8_t out[PENDANT_TELEMETRY_PKT_LEN])
{
	uint8_t flags = 0U;
	int load = cpu_load_get(true);
	volatile uint32_t *net_count =
		(volatile uint32_t *)(uintptr_t)NET_IPC_COUNT_ADDR;

	if (s != NULL && s->valid) {
		flags |= 0x01U;
	}
	if (s != NULL && s->charging) {
		flags |= 0x02U;
	}
	if (load < 0) {
		load = 0;
	}
	if (load > 1000) {
		load = 1000;
	}
	last_cpu_load = (uint16_t)load;
	last_net_hb = *net_count;

	memset(out, 0, PENDANT_TELEMETRY_PKT_LEN);
	out[0] = 1U; /* protocol version */
	out[1] = flags;
	out[2] = (uint8_t)(s != NULL ? s->rc : -EINVAL);
	out[3] = s != NULL ? s->soc : 0U;
	put_le16(out + 4, s != NULL ? s->mv : 0U);
	put_le16(out + 6, (uint16_t)(s != NULL ? s->current_ma : 0));
	put_le16(out + 8, s != NULL ? s->temp_0_1k : 0U);
	put_le16(out + 10, s != NULL ? s->gauge_flags : 0U);
	put_le16(out + 12, (uint16_t)load);
	put_le16(out + 14, 0U);
	put_le64(out + 16, s != NULL ? s->uptime_ms : (uint64_t)k_uptime_get());
	put_le32(out + 24, s != NULL ? s->seq : 0U);
	put_le32(out + 28, last_net_hb);
}

static void telemetry_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);
	telemetry_subscribed = (value == BT_GATT_CCC_NOTIFY);
}

static void bas_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);
	bas_subscribed = (value == BT_GATT_CCC_NOTIFY);
}

static ssize_t telemetry_read_cb(struct bt_conn *conn,
				 const struct bt_gatt_attr *attr,
				 void *buf, uint16_t len, uint16_t offset)
{
	struct battery_sample s;
	uint8_t pkt[PENDANT_TELEMETRY_PKT_LEN];

	battery_get(&s);
	ble_telemetry_pack(&s, pkt);
	memcpy(last_packet, pkt, sizeof(pkt));
	last_packet_len = sizeof(pkt);
	return bt_gatt_attr_read(conn, attr, buf, len, offset, pkt, sizeof(pkt));
}

static ssize_t bas_level_read_cb(struct bt_conn *conn,
				 const struct bt_gatt_attr *attr,
				 void *buf, uint16_t len, uint16_t offset)
{
	struct battery_sample s;
	uint8_t level;

	battery_get(&s);
	level = s.soc > 100U ? 100U : s.soc;
	return bt_gatt_attr_read(conn, attr, buf, len, offset, &level, 1U);
}

static int last_led_rc;

static ssize_t led_ctrl_write_cb(struct bt_conn *conn,
				 const struct bt_gatt_attr *attr,
				 const void *buf, uint16_t len, uint16_t offset,
				 uint8_t flags)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);

	if (offset != 0U) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}
	if (len != 3U) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
	}
	const uint8_t *rgb = (const uint8_t *)buf;

	last_led_rc = led_set(rgb[0], rgb[1], rgb[2]);
	return (ssize_t)len;
}

BT_GATT_SERVICE_DEFINE(battery_service,
	BT_GATT_PRIMARY_SERVICE(&bas_svc_uuid.uuid),
	BT_GATT_CHARACTERISTIC(&bas_level_uuid.uuid,
		BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,
		BT_GATT_PERM_READ, bas_level_read_cb, NULL, NULL),
	BT_GATT_CCC(bas_ccc_changed,
		BT_GATT_PERM_READ | BT_GATT_PERM_WRITE));

BT_GATT_SERVICE_DEFINE(telemetry_service,
	BT_GATT_PRIMARY_SERVICE(&telemetry_svc_uuid),
	BT_GATT_CHARACTERISTIC(&telemetry_chr_uuid.uuid,
		BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,
		BT_GATT_PERM_READ, telemetry_read_cb, NULL, NULL),
	BT_GATT_CCC(telemetry_ccc_changed,
		BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
	BT_GATT_CHARACTERISTIC(&telemetry_ctrl_uuid.uuid,
		BT_GATT_CHRC_WRITE, BT_GATT_PERM_WRITE,
		NULL, led_ctrl_write_cb, NULL));

static const struct bt_data adv_data[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

static const struct bt_data scan_data[] = {
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, TELEMETRY_SVC_UUID_VAL),
};

static int start_advertising(void)
{
	/* Slow 1.0-1.1 s connectable interval: low idle radio duty, still
	 * discoverable for diagnostics. */
	struct bt_le_adv_param param = *BT_LE_ADV_CONN_FAST_1;

	param.interval_min = 1600U;
	param.interval_max = 1760U;
	return bt_le_adv_start(&param, adv_data, ARRAY_SIZE(adv_data),
			       scan_data, ARRAY_SIZE(scan_data));
}

static void adv_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	if (!ble_ready || active_conn != NULL) {
		return;
	}
	adv_rc = start_advertising();
	printk("PENDANT_POWER_BLE: re-advertise rc=%d\n", adv_rc);
}

static K_WORK_DELAYABLE_DEFINE(adv_work, adv_work_handler);

static void ble_connected(struct bt_conn *conn, uint8_t err)
{
	if (err != 0U) {
		printk("PENDANT_POWER_BLE: connect failed err=%u\n", err);
		return;
	}
	if (active_conn != NULL) {
		bt_conn_unref(active_conn);
	}
	active_conn = bt_conn_ref(conn);
	printk("PENDANT_POWER_BLE: connected\n");
}

static void ble_disconnected(struct bt_conn *conn, uint8_t reason)
{
	if (active_conn == conn) {
		bt_conn_unref(active_conn);
		active_conn = NULL;
	}
	telemetry_subscribed = false;
	bas_subscribed = false;
	printk("PENDANT_POWER_BLE: disconnected reason=0x%02x\n", reason);
	if (ble_ready) {
		k_work_schedule(&adv_work, K_MSEC(100));
	}
}

BT_CONN_CB_DEFINE(ble_conn_cb) = {
	.connected = ble_connected,
	.disconnected = ble_disconnected,
};

void ble_telemetry_init(void)
{
	bt_addr_le_t addr = {
		.type = BT_ADDR_LE_RANDOM,
		/* Distinct from the full pendant app (...:56) so host GATT caches
		 * don't serve stale services after switching firmware builds. */
		.a.val = { 0x58, 0x34, 0x12, 0x36, 0xce, 0xf6 },
	};
	int id_err = bt_id_create(&addr, NULL);
	int err = bt_enable(NULL);

	bt_addr_le_to_str(&addr, ble_addr_str, sizeof(ble_addr_str));
	if (err != 0) {
		printk("PENDANT_POWER_BLE: bt_enable failed err=%d id_err=%d\n",
		       err, id_err);
		return;
	}
	ble_ready = true;
	adv_rc = start_advertising();
	printk("PENDANT_POWER_BLE: ready addr=%s adv_rc=%d\n",
	       ble_addr_str, adv_rc);
}

bool ble_telemetry_ready(void)
{
	return ble_ready;
}

void ble_telemetry_on_battery(const struct battery_sample *s)
{
	uint8_t pkt[PENDANT_TELEMETRY_PKT_LEN];

	if (!ble_ready || active_conn == NULL) {
		return;
	}
	ble_telemetry_pack(s, pkt);
	memcpy(last_packet, pkt, sizeof(pkt));
	last_packet_len = sizeof(pkt);
	if (telemetry_subscribed) {
		int rc = bt_gatt_notify(active_conn, &telemetry_service.attrs[2],
					pkt, sizeof(pkt));

		last_notify_rc = rc;
		if (rc == 0) {
			notify_count++;
		}
	}
	if (bas_subscribed && s != NULL) {
		uint8_t level = s->soc > 100U ? 100U : s->soc;
		int rc = bt_gatt_notify(active_conn, &battery_service.attrs[2],
					&level, 1U);

		if (rc == 0) {
			notify_count++;
		}
	}
}

static int cmd_blestatus(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	uint16_t mtu = active_conn != NULL ? bt_gatt_get_mtu(active_conn) : 0U;

	shell_print(sh,
		    "BLESTATUS addr=%s ready=%d adv_rc=%d connected=%d mtu=%u telemetry_sub=%d bas_sub=%d notifies=%u last_notify_rc=%d last_led_rc=%d",
		    ble_addr_str, ble_ready, adv_rc, active_conn != NULL, mtu,
		    telemetry_subscribed, bas_subscribed, notify_count,
		    last_notify_rc, last_led_rc);
	return 0;
}

SHELL_CMD_REGISTER(blestatus, NULL,
		   "Show BLE telemetry transport state", cmd_blestatus);

static int cmd_telemetry(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	struct battery_sample s;
	uint8_t pkt[PENDANT_TELEMETRY_PKT_LEN];
	static const char digits[] = "0123456789abcdef";
	char hex[PENDANT_TELEMETRY_PKT_LEN * 2U + 1U];

	battery_get(&s);
	ble_telemetry_pack(&s, pkt);
	for (size_t i = 0; i < sizeof(pkt); ++i) {
		hex[i * 2U] = digits[pkt[i] >> 4];
		hex[i * 2U + 1U] = digits[pkt[i] & 0x0FU];
	}
	hex[sizeof(pkt) * 2U] = '\0';
	shell_print(sh,
		    "TELEMETRY cpu_load_permille=%u net_hb=%u packet_len=%u packet_hex=%s",
		    last_cpu_load, last_net_hb, (unsigned)sizeof(pkt), hex);
	return 0;
}

SHELL_CMD_REGISTER(telemetry, NULL,
		   "Show CPU/net telemetry snapshot and packed BLE packet",
		   cmd_telemetry);

static int cmd_bleadv(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!ble_ready) {
		shell_error(sh, "bleadv: Bluetooth not ready");
		return -ENODEV;
	}
	adv_rc = start_advertising();
	shell_print(sh, "BLEADV addr=%s rc=%d", ble_addr_str, adv_rc);
	return adv_rc;
}

SHELL_CMD_REGISTER(bleadv, NULL,
		   "Restart BLE telemetry advertising", cmd_bleadv);
