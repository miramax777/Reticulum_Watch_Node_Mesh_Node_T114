#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/usb/usb_device.h>
#include "bt_crypto.h"
#include "pin_input.h"

#define EVENT(fmt, ...) printk("[%u ms] " fmt "\n", k_uptime_get_32(), ##__VA_ARGS__)
#define NUS_UUID(n) BT_UUID_128_ENCODE(n, 0xb5a3, 0xf393, 0xe0a9, 0xe50e24dcca9e)
#if defined(CONFIG_APP_LEGACY_PIN)
#define REQUIRED_LEVEL BT_SECURITY_L3
#define WRITE_SECURE BT_GATT_PERM_WRITE_AUTHEN
#define CCC_SECURE (BT_GATT_PERM_READ_AUTHEN | WRITE_SECURE)
#else
#define REQUIRED_LEVEL BT_SECURITY_L4
#define WRITE_SECURE (BT_GATT_PERM_WRITE_AUTHEN | BT_GATT_PERM_WRITE_LESC)
#define CCC_SECURE (BT_GATT_PERM_READ_AUTHEN | BT_GATT_PERM_READ_LESC | WRITE_SECURE)
#endif

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_NODELABEL(user_button), gpios);
static const struct device *const console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
static struct bt_uuid_128 nus = BT_UUID_INIT_128(NUS_UUID(0x6e400001));
static struct bt_uuid_128 rx = BT_UUID_INIT_128(NUS_UUID(0x6e400002));
static struct bt_uuid_128 tx = BT_UUID_INIT_128(NUS_UUID(0x6e400003));
static atomic_t want_advertising;
static atomic_t sample_pending;
static atomic_t detect_pending;
/* Local identity used for advertising; NEWID resets exactly this one (never identity 0). */
static uint8_t adv_id;
/* RNode KISS framing: FEND, CMD_DETECT, DETECT_REQ/DETECT_RESP, FEND. */
static const uint8_t kiss_detect_req[] = {0xc0, 0x08, 0x73, 0xc0};
static const uint8_t kiss_detect_resp[] = {0xc0, 0x08, 0x46, 0xc0};

/* A held button and a confirmation from a previous connection must not approve a new number. */
static K_MUTEX_DEFINE(confirm_lock);
static struct bt_conn *awaiting_user;
#if defined(CONFIG_APP_PASSKEY_INPUT)
static struct pin_input usb_pin;
static int64_t input_deadline;
#else
static bool released_since_prompt;
#endif

static void discard_prompt(struct bt_conn *conn)
{
	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (awaiting_user == conn) {
		bt_conn_unref(awaiting_user);
		awaiting_user = NULL;
#if defined(CONFIG_APP_PASSKEY_INPUT)
		pin_reset(&usb_pin);
#endif
	}
	k_mutex_unlock(&confirm_lock);
}

#if defined(CONFIG_APP_PASSKEY_INPUT)
static void request_pin(struct bt_conn *conn)
{
	k_mutex_lock(&confirm_lock, K_FOREVER);
	/* A line typed for an earlier attempt must not approve this one. */
	unsigned char ignored;
	for (int i = 0; i < CONFIG_USB_CDC_ACM_RINGBUF_SIZE; i++) {
		if (uart_poll_in(console, &ignored)) {
			break;
		}
	}
	if (awaiting_user) {
		bt_conn_unref(awaiting_user);
	}
	awaiting_user = bt_conn_ref(conn);
	pin_reset(&usb_pin);
	input_deadline = k_uptime_get() + 25000;
	EVENT("PIN_INPUT: type 6 digits shown on watch, then Enter (25 s). No echo; n cancels.");
	k_mutex_unlock(&confirm_lock);
}

static void poll_pin_input(void)
{
	struct bt_conn *conn = NULL;
	uint32_t value = 0;
	bool submit = false;
	unsigned char ch;
	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (awaiting_user && k_uptime_get() >= input_deadline) {
		conn = awaiting_user;
		awaiting_user = NULL;
		pin_reset(&usb_pin);
		EVENT("PIN_INPUT timed out");
	}
	/* Bounded draining keeps BLE and button work responsive during USB traffic. */
	for (int i = 0; i < 128 && uart_poll_in(console, &ch) == 0; i++) {
		if (!awaiting_user) {
			continue;
		}
		enum pin_result result = pin_feed(&usb_pin, ch);
		if (result == PIN_INVALID) {
			EVENT("PIN_INPUT invalid line; enter exactly 6 digits, then Enter");
		} else if (result == PIN_READY || result == PIN_CANCEL) {
			conn = awaiting_user;
			awaiting_user = NULL;
			submit = result == PIN_READY;
			value = usb_pin.value;
			pin_reset(&usb_pin);
		}
	}
	k_mutex_unlock(&confirm_lock);
	if (conn) {
		int err = submit ? bt_conn_auth_passkey_entry(conn, value) : bt_conn_auth_cancel(conn);
		EVENT("PIN_REPLY submitted=%u rc=%d", submit, err);
		bt_conn_unref(conn);
	}
}
#else
static void compare(struct bt_conn *conn, unsigned int passkey)
{
	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (awaiting_user) {
		bt_conn_unref(awaiting_user);
	}
	awaiting_user = bt_conn_ref(conn);
	released_since_prompt = false;
	EVENT("COMPARE %06u. If equal, confirm on peer and press USER.", passkey);
	k_mutex_unlock(&confirm_lock);
}

static void display(struct bt_conn *conn, unsigned int passkey)
{
	ARG_UNUSED(conn);
	EVENT("DISPLAY %06u. Enter on peer if requested.", passkey);
}

static void poll_user_button(void)
{
	struct bt_conn *conn = NULL;
	int pressed = gpio_pin_get_dt(&button);

	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (awaiting_user) {
		if (pressed == 0) {
			released_since_prompt = true;
		} else if (pressed == 1 && released_since_prompt) {
			conn = awaiting_user;
			awaiting_user = NULL;
		}
	}
	k_mutex_unlock(&confirm_lock);
	if (conn) {
		EVENT("USER pressed");
		int err = bt_conn_auth_passkey_confirm(conn);
		EVENT("LOCAL_CONFIRM rc=%d", err);
		bt_conn_unref(conn);
	}
}

static void log_identity(const char *tag)
{
	bt_addr_le_t ids[CONFIG_BT_ID_MAX];
	size_t count = ARRAY_SIZE(ids);
	char text[BT_ADDR_LE_STR_LEN];

	bt_id_get(ids, &count);
	if (adv_id < count) {
		bt_addr_le_to_str(&ids[adv_id], text, sizeof(text));
		EVENT("%s id=%u addr=%s", tag, adv_id, text);
	} else {
		EVENT("%s id=%u missing", tag, adv_id);
	}
}

static void count_conn(struct bt_conn *conn, void *data)
{
	ARG_UNUSED(conn);
	(*(int *)data)++;
}

static void drop_conn(struct bt_conn *conn, void *data)
{
	ARG_UNUSED(data);
	(void)bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

/*
 * NEWID: new address and IRK for the advertising identity, pairs of that identity are deleted.
 * The watch cannot resolve the new RPA, so the next pairing is always fresh with no need
 * to delete anything on the watch. Runs in the main loop, so it may block for a few seconds.
 */
static void cmd_newid(void)
{
	if (!IS_ENABLED(CONFIG_BT_PRIVACY) || adv_id == BT_ID_DEFAULT) {
		EVENT("NEWID unavailable: needs the privacy build (r3) with identity > 0");
		return;
	}
	log_identity("NEWID begin old");

	int err = bt_le_adv_stop();
	EVENT("NEWID adv_stop rc=%d", err);

	/* Advertising must be off and the link down: bt_id_reset() returns -EBUSY otherwise. */
	int links = 0;
	bt_conn_foreach(BT_CONN_TYPE_LE, drop_conn, NULL);
	for (int waited = 0; waited < 3000; waited += 20) {
		links = 0;
		bt_conn_foreach(BT_CONN_TYPE_LE, count_conn, &links);
		if (!links) {
			break;
		}
		k_sleep(K_MSEC(20));
	}
	if (links) {
		EVENT("NEWID aborted: %d connection(s) still open", links);
		atomic_set(&want_advertising, 1);
		return;
	}

	err = bt_id_reset(adv_id, NULL, NULL);
	EVENT("NEWID bt_id_reset rc=%d", err);
	if (err >= 0) {
		/*
		 * A cached RPA from the old IRK stays valid until the RPA timeout (900 s by default)
		 * and would be advertised again. bt_le_oob_get_local() forces RPA regeneration
		 * (le_force_rpa_timeout in id.c); the OOB data it returns is unused.
		 */
		struct bt_le_oob oob;
		int rpa_err = bt_le_oob_get_local(adv_id, &oob);
		EVENT("NEWID rpa_refresh rc=%d", rpa_err);
		log_identity("NEWID done new");
	}
	atomic_set(&want_advertising, 1);
}

/* Line commands over USB CDC: NEWID, ID. Anything else is reported and ignored. */
static void poll_console_command(void)
{
	static char line[24];
	static size_t used;
	static bool overflow;
	unsigned char ch;

	for (int i = 0; i < 64 && uart_poll_in(console, &ch) == 0; i++) {
		if (ch != '\r' && ch != '\n') {
			if (used < sizeof(line) - 1) {
				line[used++] = (char)ch;
			} else {
				overflow = true;
			}
			continue;
		}
		line[used] = '\0';
		if (used == 0 && !overflow) {
			continue;
		}
		/* Minimal libc has no strcasecmp. */
		for (size_t k = 0; k < used; k++) {
			if (line[k] >= 'a' && line[k] <= 'z') {
				line[k] -= 'a' - 'A';
			}
		}
		if (overflow) {
			EVENT("CMD too long, ignored");
		} else if (!strcmp(line, "NEWID")) {
			cmd_newid();
		} else if (!strcmp(line, "ID")) {
			log_identity("ID");
		} else {
			EVENT("CMD unknown: NEWID | ID");
		}
		used = 0;
		overflow = false;
	}
}
#endif

static void cancelled(struct bt_conn *conn)
{
	discard_prompt(conn);
	EVENT("AUTH_CANCEL");
}

static void paired(struct bt_conn *conn, bool bonded)
{
	discard_prompt(conn);
	EVENT("PAIR_COMPLETE bonded=%u", bonded);
}

static void failed(struct bt_conn *conn, enum bt_security_err reason)
{
	discard_prompt(conn);
	EVENT("PAIR_FAILED security_err=%d", reason);
}

static const struct bt_conn_auth_cb auth = {
#if defined(CONFIG_APP_PASSKEY_INPUT)
	.passkey_entry = request_pin, .cancel = cancelled,
#else
	.passkey_display = display, .passkey_confirm = compare, .cancel = cancelled,
#endif
};
static struct bt_conn_auth_info_cb auth_info = {
	.pairing_complete = paired, .pairing_failed = failed,
};

static void connected(struct bt_conn *conn, uint8_t err)
{
	EVENT("CONNECTED status=0x%02x", err);
	if (IS_ENABLED(CONFIG_BT_PRIVACY) && !err) {
		struct bt_conn_info info;
		if (!bt_conn_get_info(conn, &info) && info.type == BT_CONN_TYPE_LE) {
			char local[BT_ADDR_LE_STR_LEN];
			char remote[BT_ADDR_LE_STR_LEN];
			bt_addr_le_to_str(info.le.local, local, sizeof(local));
			bt_addr_le_to_str(info.le.remote, remote, sizeof(remote));
			EVENT("LINK local_id=%u local_rpa=%u local=%s remote=%s", info.id,
			      bt_addr_le_is_rpa(info.le.local), local, remote);
		}
	}
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	discard_prompt(conn);
	atomic_clear(&sample_pending);
	atomic_clear(&detect_pending);
	EVENT("DISCONNECTED hci_reason=0x%02x", reason);
}

static void recycled(void)
{
	atomic_set(&want_advertising, 1);
}

static void security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err err)
{
	EVENT("SEC_UPDATE level=%u key_bytes=%u security_err=%d", level,
	      bt_conn_enc_key_size(conn), err);
	if (!err && level >= REQUIRED_LEVEL) {
		atomic_set(&sample_pending, 1);
	}
}

BT_CONN_CB_DEFINE(events) = {
	.connected = connected, .disconnected = disconnected, .recycled = recycled,
	.security_changed = security_changed,
};

static void hr_ccc(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);
	EVENT("HR notifications=%u", value == BT_GATT_CCC_NOTIFY);
}

static void tx_ccc(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);
	atomic_set(&sample_pending, value == BT_GATT_CCC_NOTIFY);
	EVENT("NUS TX notifications=%u", value == BT_GATT_CCC_NOTIFY);
}

static ssize_t receive(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
		       uint16_t len, uint16_t offset, uint8_t flags)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);
	if (offset) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}
	/* Reply from the main loop: notifying inside the ATT write callback can block on buffers. */
	bool detect = len == sizeof(kiss_detect_req) && !memcmp(buf, kiss_detect_req, len);
	if (detect) {
		atomic_set(&detect_pending, 1);
	}
	EVENT("NUS RX bytes=%u%s", len, detect ? " KISS DETECT" : "");
	return len;
}

BT_GATT_SERVICE_DEFINE(hr_service,
	BT_GATT_PRIMARY_SERVICE(BT_UUID_HRS),
	BT_GATT_CHARACTERISTIC(BT_UUID_HRS_MEASUREMENT, BT_GATT_CHRC_NOTIFY,
			       BT_GATT_PERM_NONE, NULL, NULL, NULL),
	BT_GATT_CCC(hr_ccc, CCC_SECURE));

BT_GATT_SERVICE_DEFINE(nus_service,
	BT_GATT_PRIMARY_SERVICE(&nus),
	BT_GATT_CHARACTERISTIC(&rx.uuid, BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
			       WRITE_SECURE, NULL, receive, NULL),
	BT_GATT_CHARACTERISTIC(&tx.uuid, BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE, NULL, NULL, NULL),
	BT_GATT_CCC(tx_ccc, CCC_SECURE));

static void send_sample(struct bt_conn *conn, void *data)
{
	ARG_UNUSED(data);
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) || info.state != BT_CONN_STATE_CONNECTED) {
		return;
	}
	const struct bt_gatt_attr *value = bt_gatt_find_by_uuid(nus_service.attrs,
							       nus_service.attr_count, &tx.uuid);
	if (value && bt_conn_get_security(conn) >= REQUIRED_LEVEL &&
	    bt_gatt_is_subscribed(conn, value, BT_GATT_CCC_NOTIFY)) {
		const uint8_t byte = 0x54;
		int err = bt_gatt_notify(conn, value, &byte, sizeof(byte));
		EVENT("NUS TX sample rc=%d", err);
	}
}

/* Bench round trip: watch writes DETECT to RX, the node answers on the protected TX. */
static void send_detect_reply(struct bt_conn *conn, void *data)
{
	ARG_UNUSED(data);
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) || info.state != BT_CONN_STATE_CONNECTED) {
		return;
	}
	const struct bt_gatt_attr *value = bt_gatt_find_by_uuid(nus_service.attrs,
							       nus_service.attr_count, &tx.uuid);
	if (!value || bt_conn_get_security(conn) < REQUIRED_LEVEL ||
	    !bt_gatt_is_subscribed(conn, value, BT_GATT_CCC_NOTIFY)) {
		EVENT("NUS TX DETECT_RESP skipped: TX not subscribed at required level");
		return;
	}
	int err = bt_gatt_notify(conn, value, kiss_detect_resp, sizeof(kiss_detect_resp));
	EVENT("NUS TX DETECT_RESP rc=%d", err);
}

static const struct bt_data advertising[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
	BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE, BT_BYTES_LIST_LE16(CONFIG_BT_DEVICE_APPEARANCE)),
	BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HRS_VAL)),
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};
static const struct bt_data scan_response[] = {
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, NUS_UUID(0x6e400001)),
};

/* Bluetooth Core sample data for f4, in the byte order used by Zephyr's SMP. */
static int check_pairing_f4(void)
{
	static const uint8_t u[32] = {
		0xe6, 0x9d, 0x35, 0x0e, 0x48, 0x01, 0x03, 0xcc,
		0xdb, 0xfd, 0xf4, 0xac, 0x11, 0x91, 0xf4, 0xef,
		0xb9, 0xa5, 0xf9, 0xe9, 0xa7, 0x83, 0x2c, 0x5e,
		0x2c, 0xbe, 0x97, 0xf2, 0xd2, 0x03, 0xb0, 0x20,
	};
	static const uint8_t v[32] = {
		0xfd, 0xc5, 0x7f, 0xf4, 0x49, 0xdd, 0x4f, 0x6b,
		0xfb, 0x7c, 0x9d, 0xf1, 0xc2, 0x9a, 0xcb, 0x59,
		0x2a, 0xe7, 0xd4, 0xee, 0xfb, 0xfc, 0x0a, 0x90,
		0x9a, 0xbb, 0xf6, 0x32, 0x3d, 0x8b, 0x18, 0x55,
	};
	static const uint8_t x[16] = {
		0xab, 0xae, 0x2b, 0x71, 0xec, 0xb2, 0xff, 0xff,
		0x3e, 0x73, 0x77, 0xd1, 0x54, 0x84, 0xcb, 0xd5,
	};
	static const uint8_t expected[16] = {
		0x2d, 0x87, 0x74, 0xa9, 0xbe, 0xa1, 0xed, 0xf1,
		0x1c, 0xbd, 0xa9, 0x07, 0xf1, 0x16, 0xc9, 0xf2,
	};
	uint8_t result[16];
	int err = bt_crypto_f4(u, v, x, 0, result);
	if (err) {
		return err;
	}
	return memcmp(result, expected, sizeof(result)) == 0 ? 0 : -EBADMSG;
}

int main(void)
{
	uint32_t dtr = 0;
	struct bt_le_adv_param adv = *BT_LE_ADV_CONN_FAST_2;
	if (IS_ENABLED(CONFIG_APP_SC_PIN_STATIC)) {
		adv.options |= BT_LE_ADV_OPT_USE_IDENTITY;
	}
	if (!device_is_ready(console) || usb_enable(NULL)) {
		return 1;
	}
	while (!dtr) {
		uart_line_ctrl_get(console, UART_LINE_CTRL_DTR, &dtr);
		k_sleep(K_MSEC(50));
	}
	k_sleep(K_MSEC(300));
#if defined(CONFIG_APP_LEGACY_PIN)
	EVENT("RNode L3 / Zephyr 4.1.0 / Legacy Passkey / L3 / diagnostic only");
#elif defined(CONFIG_APP_SC_ENCKEY_COMPAT)
	EVENT("RNode K4 / Zephyr 4.1.0 / SC Passkey Entry / L4 / EncKey echo");
#elif defined(CONFIG_APP_SC_PIN_STATIC)
	EVENT("RNode S4 / Zephyr 4.1.0 / SC Passkey Entry / L4 / static identity");
#elif defined(CONFIG_APP_SC_PIN)
	EVENT("RNode P4 / Zephyr 4.1.0 / SC Passkey Entry / L4");
#else
	EVENT("RNode Z / Zephyr 4.1.0 / %s / Numeric Comparison / L4 / DETECT reply / NEWID",
	      IS_ENABLED(CONFIG_BT_PRIVACY) ? "r3 privacy" : "r2");
#endif
	int err = check_pairing_f4();
	EVENT("SELFTEST f4 rc=%d", err);
	if (err) {
		return 1;
	}
	err = gpio_is_ready_dt(&button) ? gpio_pin_configure_dt(&button, GPIO_INPUT) : -ENODEV;
	if (!err) {
		err = bt_conn_auth_cb_register(&auth);
	}
	if (!err) {
		err = bt_conn_auth_info_cb_register(&auth_info);
	}
	if (!err) {
		err = bt_enable(NULL);
	}
	if (!err) {
		err = settings_load();
	}
#if defined(CONFIG_BT_PRIVACY)
	/* Separate identities: r2=0, r3=1, legacy=2, PIN=3, static=4, EncKey=5. */
	if (!err) {
		const uint8_t target = IS_ENABLED(CONFIG_APP_SC_ENCKEY_COMPAT) ? 5 :
			(IS_ENABLED(CONFIG_APP_SC_PIN_STATIC) ? 4 :
			(IS_ENABLED(CONFIG_APP_SC_PIN) ? 3 :
			 (IS_ENABLED(CONFIG_APP_LEGACY_PIN) ? 2 : 1)));
		err = -EINVAL;
		for (int attempt = 0; attempt < CONFIG_BT_ID_MAX; attempt++) {
			bt_addr_le_t ids[CONFIG_BT_ID_MAX];
			size_t count = ARRAY_SIZE(ids);
			bt_id_get(ids, &count);
			if (count > target && !bt_addr_le_eq(&ids[target], BT_ADDR_LE_ANY)) {
				adv.id = target;
				adv_id = target;
				err = 0;
				break;
			}
			int id = bt_id_create(NULL, NULL);
			if (id < 0) {
				err = id;
				break;
			}
		}
	}
#endif
	if (err) {
		EVENT("INIT_FAILED rc=%d", err);
		return 1;
	}
#if !defined(CONFIG_APP_PASSKEY_INPUT)
	log_identity("ID");
#endif
	atomic_set(&want_advertising, 1);
	for (;;) {
		if (atomic_cas(&want_advertising, 1, 0)) {
			err = bt_le_adv_start(&adv, advertising,
					      ARRAY_SIZE(advertising), scan_response,
					      ARRAY_SIZE(scan_response));
			EVENT("ADVERTISING rc=%d", err);
			if (err && err != -EALREADY) {
				k_sleep(K_SECONDS(1));
				atomic_set(&want_advertising, 1);
			}
		}
#if defined(CONFIG_APP_PASSKEY_INPUT)
		poll_pin_input();
#else
		poll_user_button();
		poll_console_command();
#endif
		if (atomic_cas(&sample_pending, 1, 0)) {
			bt_conn_foreach(BT_CONN_TYPE_LE, send_sample, NULL);
		}
		if (atomic_cas(&detect_pending, 1, 0)) {
			bt_conn_foreach(BT_CONN_TYPE_LE, send_detect_reply, NULL);
		}
		k_sleep(K_MSEC(20));
	}
}
