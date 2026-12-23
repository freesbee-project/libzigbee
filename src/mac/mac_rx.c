/* SPDX-License-Identifier: Apache-2.0 */
/* Hand-over of received frames from the radio interrupt, and their dispatch in
 * main context (mac.md 2.1, 4.2). The receive filter itself is in mac_frame.c. */
#include "mac_int.h"
#include "drv_hw.h"
#include "drv_radio.h"
#include "ev.h"
#include "zb_buffer.h"
#include "zb_task_queue.h"

/* Entries of TL_Q_EV_TASK kept for internal tasks (mac.md 2.1). */
#define MAC_RX_TASKQ_RESERVE 5

/* MAC command identifiers (mac.md 3.4). */
#define MAC_CMD_ASSOC_REQ    0x01
#define MAC_CMD_ASSOC_RSP    0x02
#define MAC_CMD_DISASSOC     0x03
#define MAC_CMD_DATA_REQ     0x04
#define MAC_CMD_PAN_CONFLICT 0x05
#define MAC_CMD_ORPHAN       0x06
#define MAC_CMD_BEACON_REQ   0x07
#define MAC_CMD_REALIGN      0x08

static void mac_rxTask(void *arg);

/* Interrupt context. rxBuf is the receive area of the frame, data its first
 * octet, len its length with the check sequence. The buffer is released here
 * for acknowledgements and for frames that cannot be queued; otherwise the
 * library keeps it and the frame is parsed by mac_rxTask. */
_attribute_ram_code_ void zb_macDataRecvHandler(u8 *rxBuf, u8 *data, u8 len, u8 ackPkt,
						u32 timestamp, s8 rssi)
{
	zb_buf_t *buf = (zb_buf_t *)tl_phyRxBufTozbBuf(rxBuf);

	(void)timestamp;

	if (ackPkt) {
		/* Acknowledgement: 2 octets of frame control, the sequence number, the
		 * check sequence. */
		if (len >= 5) {
			mac_txAckReceived(data[2], (data[0] & (MAC_FCF_PENDING & 0xff)) != 0, rssi);
		}
		zb_buf_free(buf);
		return;
	}

	/* Shortest frame: 3 octets of header and the check sequence. */
	if (len < 5) {
		zb_buf_free(buf);
		return;
	}

	if ((u8)(ZB_TASKQ_USERUSE_SIZE - tl_zbUserTaskQNum()) <= MAC_RX_TASKQ_RESERVE) {
		zb_buf_free(buf);
		return;
	}

	buf->hdr.rssi = rssi;
	(void)tl_zbTaskPost(mac_rxTask, buf);
}

/* Drops a frame in main context: releases its buffer. */
static void mac_rxDrop(mac_rxFrame_t *rx)
{
	zb_buf_free(rx->buf);
}

/* Main context: dispatch of one received frame to its handler, which owns the
 * buffer from then on. Frames not handled here are released. */
static void mac_rxCommand(mac_rxFrame_t *rx)
{
	u8 id = rx->payload[0];
	bool scanAllowed = (id == MAC_CMD_REALIGN);

	if (mac_mlmeAssocAwaitingData() && id != MAC_CMD_ASSOC_RSP) {
		mac_rxDrop(rx);
		return;
	}
	if (mac_mlmeScanning() && !scanAllowed) {
		mac_rxDrop(rx);
		return;
	}

	switch (id) {
	case MAC_CMD_ASSOC_REQ:
#if ZB_ED_ROLE
		mac_rxDrop(rx);
#else
		mac_rxAssocReq(rx);
#endif
		break;
	case MAC_CMD_ASSOC_RSP:
		mac_rxAssocRsp(rx);
		break;
	case MAC_CMD_DISASSOC:
		mac_rxDisassoc(rx);
		break;
	case MAC_CMD_DATA_REQ:
#if ZB_ED_ROLE
		mac_rxDrop(rx);
#else
		mac_rxDataReq(rx);
#endif
		break;
	case MAC_CMD_PAN_CONFLICT:
#if ZB_COORDINATOR_ROLE
		mac_rxPanConflict(rx);
#else
		mac_rxDrop(rx);
#endif
		break;
	case MAC_CMD_ORPHAN:
#if ZB_ED_ROLE
		mac_rxDrop(rx);
#else
		mac_rxOrphan(rx);
#endif
		break;
	case MAC_CMD_BEACON_REQ:
#if ZB_ED_ROLE
		mac_rxDrop(rx);
#else
		mac_rxBeaconReq(rx);
#endif
		break;
	case MAC_CMD_REALIGN:
		mac_rxRealign(rx);
		break;
	default:
		/* Unknown command. */
		mac_rxDrop(rx);
		break;
	}
}

/* Main context: the deferred part of zb_macDataRecvHandler. The argument is the
 * buffer. The length, time stamp and signal strength are read from the receive
 * area again, as the interrupt did. */
static void mac_rxTask(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	u8 *p = tl_zbBufToPhyRxBuf((u8 *)buf);
	u8 len = (u8)ZB_RADIO_ACTUAL_PAYLOAD_LEN(p);
	mac_rxFrame_t rx;

	if (len < 2) {
		zb_buf_free(buf);
		return;
	}

	rx.buf = buf;
	rx.frame = p + ZB_RADIO_RX_HDR_LEN;
	/* The check sequence is not part of the header. */
	if (!mac_hdrParse(&rx.hdr, rx.frame, (u8)(len - 2))) {
		zb_buf_free(buf);
		return;
	}
	rx.payload = rx.frame + rx.hdr.len;
	rx.payloadLen = (u8)(len - 2 - rx.hdr.len);
	if (rx.payloadLen == 0) {
		mac_rxDrop(&rx);
		return;
	}

	rx.rssi = buf->hdr.rssi;
	rx.lqi = rf_getLqi(rx.rssi);
	rx.timestamp = ZB_RADIO_TIMESTAMP_GET(p);

	if (rx.hdr.dstMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		if (rx.hdr.dst.shortAddr == 0xffffu) {
			g_sysDiags.macRxBcast++;
		} else {
			g_sysDiags.macRxUcast++;
		}
	}

	switch (MAC_FCF_TYPE(rx.hdr.fcf)) {
	case MAC_FRAME_TYPE_BEACON:
		mac_rxBeacon(&rx);
		break;
	case MAC_FRAME_TYPE_DATA:
		if (mac_mlmeScanning()) {
			mac_rxDrop(&rx);
		} else {
			mac_rxData(&rx);
		}
		break;
	case MAC_FRAME_TYPE_COMMAND:
		mac_rxCommand(&rx);
		break;
	default:
		mac_rxDrop(&rx);
		break;
	}
}
