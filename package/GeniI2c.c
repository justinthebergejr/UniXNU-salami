/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "GeniI2c.h"

static uint32_t rd(GeniI2c *g, uint32_t reg) {return g->io.read(g->io.ctx, reg);}
static void wr(GeniI2c *g, uint32_t reg, uint32_t value) {g->io.write(g->io.ctx, reg, value);}

static int prepare(GeniI2c *g, const GeniIo *io, uint8_t address, uint32_t *config, int stream)
{
    for (unsigned i = 0; i < sizeof *g; ++i) ((uint8_t *)g)[i] = 0;
    g->io = *io;
    g->address = address;
    const uint32_t proto = (rd(g, GENI_FW_REVISION) >> 8) & 0xffu, clock = rd(g, GENI_CLK_CFG);
    if (config) *config = (proto << 24) | (clock & 0xffffffu);
    if (proto != GENI_PROTO_I2C || (rd(g, GENI_IF_DISABLE) & 1u) || !(clock & 1u) || !rd(g, GENI_SCL_COUNTERS)) return -1;
    if (stream) {
        const uint32_t depth = (rd(g, GENI_HW_PARAM_1) >> 16) & 0x3fu;
        if (depth < 4 || (rd(g, GENI_STATUS) & 1u)) return -1;
        wr(g, GENI_SE_IRQ_EN, rd(g, GENI_SE_IRQ_EN) & ~GENI_SE_M_IRQ_EN);
        wr(g, GENI_RX_WATERMARK, depth - 2);
        wr(g, GENI_RX_RFR_WATERMARK, depth);
    }
    wr(g, GENI_DMA_MODE, 0);
    /* 8-bit words, 4 per FIFO word, least significant byte first on the wire. */
    wr(g, GENI_TX_PACK0, 0x7f8fe); wr(g, GENI_TX_PACK1, 0xffefe);
    wr(g, GENI_RX_PACK0, 0x7f8fe); wr(g, GENI_RX_PACK1, 0xffefe);
    wr(g, GENI_BYTE_GRAN, 0);
    wr(g, GENI_TX_WATERMARK, 0);
    wr(g, GENI_M_IRQ_CLEAR, 0xffffffffu);
    wr(g, GENI_M_IRQ_EN, GENI_M_IRQ_WANTED | (stream ? GENI_M_RX_WATERMARK | GENI_M_RX_LAST : 0));
    if (!stream) wr(g, GENI_SE_IRQ_EN, rd(g, GENI_SE_IRQ_EN) | GENI_SE_M_IRQ_EN);
    g->streaming = (uint8_t)stream;
    return 0;
}

int geni_i2c_prepare(GeniI2c *g, const GeniIo *io, uint8_t address, uint32_t *config)
{
    return prepare(g, io, address, config, 0);
}

int geni_i2c_prepare_stream(GeniI2c *g, const GeniIo *io, uint8_t address, uint32_t *config)
{
    return prepare(g, io, address, config, 1);
}

/* Starts one write command of length bytes (at most 8); the data goes in when the engine asks for it (TX watermark). */
static void write_command(GeniI2c *g, const uint8_t *bytes, uint32_t length, int hold)
{
    g->tx[0] = g->tx[1] = 0;
    for (uint32_t i = 0; i < length; ++i) g->tx[i / 4] |= (uint32_t)bytes[i] << (8 * (i % 4));
    g->tx_words = (uint8_t)((length + 3) / 4);
    g->length = length;
    g->hold = (uint8_t)hold;
    wr(g, GENI_TX_LEN, length);
    wr(g, GENI_M_CMD0, (GENI_OP_WRITE << 27) | ((uint32_t)g->address << 9) | (hold ? GENI_STOP_STRETCH : 0));
    wr(g, GENI_TX_WATERMARK, 1);
    g->phase = GeniTxWait;
}

int geni_i2c_start_write(GeniI2c *g, uint8_t reg, uint8_t value)
{
    if (g->streaming || g->phase != GeniIdle) return -1;
    g->reading = 0; g->reg = reg; g->value = value; g->error = GeniOk;
    const uint8_t bytes[2] = {reg, value};
    write_command(g, bytes, 2, 0);
    return 0;
}

int geni_i2c_start_read(GeniI2c *g, uint8_t reg)
{
    if (g->streaming || g->phase != GeniIdle) return -1;
    g->reading = 1; g->rx_length = 1; g->reg = reg; g->error = GeniOk;
    write_command(g, &reg, 1, 1);
    return 0;
}

int geni_i2c_start_write_bytes(GeniI2c *g, const uint8_t *bytes, uint32_t length)
{
    if (g->streaming || g->phase != GeniIdle || !length || length > 8) return -1;
    g->reading = 0; g->error = GeniOk;
    write_command(g, bytes, length, 0);
    return 0;
}

int geni_i2c_start_read_bytes(GeniI2c *g, const uint8_t *bytes, uint32_t length, uint32_t read_length)
{
    if (g->streaming || g->phase != GeniIdle || !length || length > 4 || !read_length || read_length > 4) return -1;
    g->reading = 1; g->rx_length = (uint8_t)read_length; g->error = GeniOk;
    write_command(g, bytes, length, 1);
    return 0;
}

static int stream_start(GeniI2c *g, const uint8_t *tx, uint8_t *rx, uint32_t length)
{
    if (!g->streaming || g->phase != GeniIdle || (!tx && !rx) || !length || length > 0xffffffu) return -1;
    g->stream_tx = tx;
    g->stream_rx = rx;
    g->stream_remaining = length;
    g->error = GeniOk;
    g->phase = tx ? GeniTxWait : GeniReadDone;
    wr(g, tx ? GENI_TX_LEN : GENI_RX_LEN, length);
    wr(g, GENI_M_CMD0, ((tx ? GENI_OP_WRITE : GENI_OP_READ) << 27) | ((uint32_t)g->address << 9));
    if (tx) wr(g, GENI_TX_WATERMARK, 1);
    return 0;
}

int geni_i2c_start_stream_write(GeniI2c *g, const uint8_t *bytes, uint32_t length)
{
    return stream_start(g, bytes, 0, length);
}

int geni_i2c_start_stream_read(GeniI2c *g, uint8_t *bytes, uint32_t length)
{
    return stream_start(g, 0, bytes, length);
}

static int finish(GeniI2c *g, int error, uint32_t status)
{
    g->phase = GeniIdle;
    g->stream_tx = 0;
    g->stream_rx = 0;
    wr(g, GENI_TX_WATERMARK, 0);
    if (!error) {g->done++; return GeniDone;}
    g->error = (uint8_t)error;
    g->error_status = status;
    g->failed++;
    return GeniFailed;
}

static int stream_event(GeniI2c *g, uint32_t status)
{
    if (g->stream_tx && (status & GENI_M_TX_WATERMARK) && !(status & GENI_I2C_M_CMD_DONE) &&
        (rd(g, GENI_TX_FIFO_STATUS) & 0xfffffffu) <= 1) {
        /* At watermark 1 there is room for at least two words, as for register writes. */
        for (unsigned word = 0; word < 2 && g->stream_remaining; ++word) {
            uint32_t packed = 0;
            for (unsigned shift = 0; shift < 32 && g->stream_remaining; shift += 8) {
                packed |= (uint32_t)*g->stream_tx++ << shift;
                --g->stream_remaining;
            }
            wr(g, GENI_TX_FIFO, packed);
        }
        if (!g->stream_remaining) wr(g, GENI_TX_WATERMARK, 0);
    }
    if (g->stream_rx && (status & (GENI_M_RX_WATERMARK | GENI_M_RX_LAST | GENI_I2C_M_CMD_DONE))) {
        uint32_t words = rd(g, GENI_RX_FIFO_STATUS) & 0x1ffffffu;
        while (words-- && g->stream_remaining) {
            uint32_t packed = rd(g, GENI_RX_FIFO);
            for (unsigned byte = 0; byte < 4 && g->stream_remaining; ++byte) {
                *g->stream_rx++ = (uint8_t)packed;
                packed >>= 8;
                --g->stream_remaining;
            }
        }
    }
    if (!(status & GENI_I2C_M_CMD_DONE)) return GeniPending;
    return finish(g, g->stream_remaining ? (g->stream_rx ? GeniErrNoData : GeniErrState) : GeniOk, status);
}

int geni_i2c_event(GeniI2c *g, uint32_t status)
{
    if (!status) return GeniPending;
    switch (g->phase) {
    case GeniIdle:
        g->stray++;
        return GeniPending;
    case GeniCancelling:
        if (status & GENI_I2C_M_CMD_CANCEL) return finish(g, GeniErrTimeout, g->error_status);
        return GeniPending;
    case GeniAborting:
        if (status & GENI_I2C_M_CMD_ABORT) return finish(g, GeniErrTimeout, g->error_status);
        return GeniPending;
    default:
        break;
    }
    /* A failed command also ends with CMD_DONE; the error bits decide. */
    if (status & GENI_I2C_M_ERRORS) return finish(g, GeniErrBus, status);
    if (g->stream_tx || g->stream_rx) return stream_event(g, status);
    if (g->phase == GeniTxWait) {
        if (status & GENI_M_TX_WATERMARK) {
            for (unsigned i = 0; i < g->tx_words; ++i) wr(g, GENI_TX_FIFO, g->tx[i]);
            wr(g, GENI_TX_WATERMARK, 0);
            g->phase = GeniWriteDone;
        }
        if (!(status & GENI_I2C_M_CMD_DONE)) return GeniPending;
        if (g->phase == GeniTxWait) return finish(g, GeniErrState, status);  /* done before the data went in */
    }
    if (!(status & GENI_I2C_M_CMD_DONE)) return GeniPending;
    if (g->phase == GeniWriteDone) {
        if (!g->reading) return finish(g, GeniOk, 0);
        wr(g, GENI_RX_LEN, g->rx_length);
        wr(g, GENI_M_CMD0, (GENI_OP_READ << 27) | ((uint32_t)g->address << 9));
        g->phase = GeniReadDone;
        return GeniPending;
    }
    /* GeniReadDone */
    if (!(rd(g, GENI_RX_FIFO_STATUS) & 0x1ffffffu)) return finish(g, GeniErrNoData, status);
    g->rx = rd(g, GENI_RX_FIFO);
    g->data = (uint8_t)g->rx;
    return finish(g, GeniOk, 0);
}

int geni_i2c_poll(GeniI2c *g)
{
    const uint32_t status = rd(g, GENI_M_IRQ_STATUS);
    if (status) wr(g, GENI_M_IRQ_CLEAR, status);
    return g->phase == GeniIdle ? GeniPending : geni_i2c_event(g, status);
}

int geni_i2c_timeout(GeniI2c *g)
{
    switch (g->phase) {
    case GeniIdle:
        return GeniPending;
    case GeniCancelling:
        wr(g, GENI_M_CMD_CTRL, GENI_CMD_CTRL_ABORT);
        g->phase = GeniAborting;
        return GeniPending;
    case GeniAborting:
        return finish(g, GeniErrTimeout, g->error_status);
    default:
        g->timeouts++;
        g->error_status = rd(g, GENI_M_IRQ_STATUS);
        wr(g, GENI_TX_WATERMARK, 0);
        wr(g, GENI_M_CMD_CTRL, GENI_CMD_CTRL_CANCEL);
        g->phase = GeniCancelling;
        return GeniPending;
    }
}
