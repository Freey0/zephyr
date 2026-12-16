/*
 * Copyright (c) 2026 WenBin Zhang
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <zephyr/canbus/isotp.h>
#include <zephyr/drivers/can.h>
#include <zephyr/drivers/can/can_fake.h>
#include <zephyr/fff.h>
#include <zephyr/ztest.h>

DEFINE_FFF_GLOBALS;

#define RX_ID 0x18
#define TX_ID 0x19

/* Classical CAN DLC values 9 to 15 also mean 8 data bytes (ISO 11898-1) */
#define CLASSIC_DLC_ABOVE_8 15U

static const struct device *const can_dev = DEVICE_DT_GET(DT_NODELABEL(fake_can));

static const struct isotp_msg_id rx_addr = {
	.std_id = RX_ID,
};
static const struct isotp_msg_id tx_addr = {
	.std_id = TX_ID,
};
static const struct isotp_fc_opts fc_opts = {
	.bs = 0,
	.stmin = 0,
};

static struct isotp_recv_ctx recv_ctx;
static can_rx_callback_t rx_cb;
static void *rx_cb_user_data;
static struct can_frame last_tx_frame;

static int add_rx_filter_fake(const struct device *dev, can_rx_callback_t callback,
			      void *user_data, const struct can_filter *filter)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(filter);

	rx_cb = callback;
	rx_cb_user_data = user_data;

	return 0;
}

static int send_fake(const struct device *dev, const struct can_frame *frame,
		     k_timeout_t timeout, can_tx_callback_t callback, void *user_data)
{
	ARG_UNUSED(timeout);

	last_tx_frame = *frame;
	if (callback != NULL) {
		callback(dev, 0, user_data);
	}

	return 0;
}

static void deliver(uint8_t dlc, const uint8_t *data, size_t len)
{
	struct can_frame frame = {
		.id = RX_ID,
		.dlc = dlc,
	};

	/* Fill the whole data field so that bytes past the frame's 8 data
	 * bytes are clearly not part of the message.
	 */
	memset(frame.data, 0xEE, sizeof(frame.data));
	memcpy(frame.data, data, len);

	zassert_not_null(rx_cb, "no RX filter added");
	rx_cb(can_dev, &frame, rx_cb_user_data);

	/* Let the ISO-TP work queue process the frame */
	k_sleep(K_MSEC(10));
}

ZTEST(isotp_classic_dlc, test_ff_cf_with_dlc_above_8)
{
	/* 13 byte message: FF carries 6 bytes, the CF the remaining 7 */
	static const uint8_t expected[13] = {
		0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
	};
	const uint8_t ff[8] = { 0x10, sizeof(expected), 0, 1, 2, 3, 4, 5 };
	const uint8_t cf[8] = { 0x21, 6, 7, 8, 9, 10, 11, 12 };
	uint8_t buf[32];
	int ret;

	ret = isotp_bind(&recv_ctx, can_dev, &rx_addr, &tx_addr, &fc_opts, K_NO_WAIT);
	zassert_equal(ret, ISOTP_N_OK, "binding failed (%d)", ret);

	deliver(CLASSIC_DLC_ABOVE_8, ff, sizeof(ff));

	zassert_true(fake_can_send_fake.call_count > 0, "no flow control frame sent");
	zassert_equal(last_tx_frame.data[0] & 0xF0, 0x30, "sent frame is not a flow control");

	deliver(CLASSIC_DLC_ABOVE_8, cf, sizeof(cf));

	ret = isotp_recv(&recv_ctx, buf, sizeof(buf), K_MSEC(100));
	zassert_equal(ret, sizeof(expected), "received %d bytes, expected %zu", ret,
		      sizeof(expected));
	zassert_mem_equal(buf, expected, sizeof(expected));

	isotp_unbind(&recv_ctx);
}

ZTEST(isotp_classic_dlc, test_sf_with_dlc_above_8)
{
	static const uint8_t expected[7] = { 1, 2, 3, 4, 5, 6, 7 };
	const uint8_t sf[8] = { 0x07, 1, 2, 3, 4, 5, 6, 7 };
	uint8_t buf[32];
	int ret;

	ret = isotp_bind(&recv_ctx, can_dev, &rx_addr, &tx_addr, &fc_opts, K_NO_WAIT);
	zassert_equal(ret, ISOTP_N_OK, "binding failed (%d)", ret);

	deliver(CLASSIC_DLC_ABOVE_8, sf, sizeof(sf));

	ret = isotp_recv(&recv_ctx, buf, sizeof(buf), K_MSEC(100));
	zassert_equal(ret, sizeof(expected), "received %d bytes, expected %zu", ret,
		      sizeof(expected));
	zassert_mem_equal(buf, expected, sizeof(expected));

	isotp_unbind(&recv_ctx);
}

static void isotp_classic_dlc_before(void *fixture)
{
	ARG_UNUSED(fixture);

	RESET_FAKE(fake_can_add_rx_filter);
	RESET_FAKE(fake_can_send);
	fake_can_add_rx_filter_fake.custom_fake = add_rx_filter_fake;
	fake_can_send_fake.custom_fake = send_fake;
	rx_cb = NULL;
	memset(&last_tx_frame, 0, sizeof(last_tx_frame));
}

ZTEST_SUITE(isotp_classic_dlc, NULL, NULL, isotp_classic_dlc_before, NULL, NULL);
