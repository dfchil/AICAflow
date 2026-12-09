/* CRI ADX's file header and its predictor's coefficients, from the format's
 * public descriptions. The decoding is adx_decode.c's, which a program that
 * brings its own coefficients can link without the C library's math. */
#include <aicaflow/adx.h>

#include <math.h>
#include <string.h>

#include <aicaflow/result.h>

enum {
    HEADER_MAGIC = 0x8000,
    /* The data starts this far past the 16-bit offset at byte 2, and the six
     * bytes ahead of it read "(c)CRI". */
    DATA_PAST_OFFSET = 4,
    MARK_BYTES = 6,
    FIXED_BYTES = 0x14, /* The fields every version holds. */
    ENCODING_STANDARD = 3,
    BITS_PER_CODE = 4,
    FLAGS_ENCRYPTED = 0x08,
    /* Where a version's loop fields start: a flag, the first frame and its
     * byte, the end frame and its byte, 4 bytes each. */
    LOOP_V3 = 0x18,
    LOOP_V4 = 0x24,
    LOOP_BYTES = 20
};

static uint32_t be16(const uint8_t *at) {
    return (uint32_t)at[0] << 8 | at[1];
}

static uint32_t be32(const uint8_t *at) {
    return be16(at) << 16 | be16(at + 2);
}

int afx_adx_info(const void *file, size_t size, afx_adx_info_t *info) {
    const uint8_t *header = file;
    *info = (afx_adx_info_t){0};
    if (size < DATA_PAST_OFFSET) return -AFX_BAD_BOUNDS;
    if (be16(header) != HEADER_MAGIC) return -AFX_BAD_FORMAT;
    uint32_t data = be16(header + 2) + DATA_PAST_OFFSET;
    if (data < FIXED_BYTES + MARK_BYTES) return -AFX_BAD_FORMAT;
    if (size < data) {
        info->data_offset = data;
        return -AFX_BAD_BOUNDS;
    }
    if (memcmp(header + data - MARK_BYTES, "(c)CRI", MARK_BYTES)) return -AFX_BAD_FORMAT;
    uint32_t version = header[0x12];
    if (header[4] != ENCODING_STANDARD || header[5] != AFX_ADX_BLOCK_BYTES || header[6] != BITS_PER_CODE ||
        header[7] < 1 || header[7] > AFX_ADX_MAX_CHANNELS || header[0x13] & FLAGS_ENCRYPTED)
        return -AFX_UNSUPPORTED;
    info->channels = header[7];
    info->rate_hz = be32(header + 8);
    info->frames = be32(header + 0xc);
    info->cutoff_hz = be16(header + 0x10);
    info->data_offset = data;
    if (!info->rate_hz) return -AFX_BAD_FORMAT;
    uint32_t loop = version == 3 ? LOOP_V3 : version == 4 ? LOOP_V4 : 0;
    if (loop && data - MARK_BYTES >= loop + LOOP_BYTES && be32(header + loop)) {
        info->loop_start = be32(header + loop + 4);
        info->loop_end = be32(header + loop + 12);
        info->looped = info->loop_start < info->loop_end;
    }
    return AFX_OK;
}

void afx_adx_coefficients(uint32_t cutoff_hz, uint32_t rate_hz, int16_t *k0, int16_t *k1) {
    const double pi = 3.14159265358979323846, root2 = 1.41421356237309504880;
    double a = root2 - cos(2.0 * pi * (double)cutoff_hz / (double)rate_hz);
    double b = root2 - 1.0;
    double c = (a - sqrt((a + b) * (a - b))) / b;
    /* Truncated towards 0, which gives the values files are encoded with:
     * 7334 and -3283 for 500 Hz at 44100 Hz. */
    *k0 = (int16_t)(c * 8192.0);
    *k1 = (int16_t)(c * c * -4096.0);
}
