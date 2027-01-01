/* Streamed audio: sample data the program produces while it plays, such as
 * decoded music, speech or a movie's sound track.
 *
 * A stream owns one ring of sample data per channel in AICA RAM and one flow
 * that loops over the rings. The program writes planar sample data; the
 * library stages it and moves it to the rings by G2 DMA, 32 bytes at a time,
 * just behind the play position. The play position comes from the firmware's
 * timer, which counts the AICA's own sample clock, so it does not drift.
 * See docs/design/stream-channel.md. */
#ifndef AICAFLOW_STREAM_H
#define AICAFLOW_STREAM_H

#include <stdint.h>

#include <aicaflow/host.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFX_STREAM_MAX_CHANNELS 4u
/* Streams open at one time. */
#define AFX_STREAM_MAX_OPEN 4u

enum {
    AFX_STREAM_PCM16 = 0, /* Signed 16-bit little-endian; 16 frames to a 32-byte block. */
    /* AICA 4-bit ADPCM, low nibble first; 64 frames to a block. The chip keeps
     * its decoder state across the ring's wrap, so encode each channel as one
     * continuous stream from the encoder's reset state, and begin again from
     * that state after afx_stream_stop(). */
    AFX_STREAM_ADPCM = 1
};

typedef struct {
    uint32_t channels; /* 1..AFX_STREAM_MAX_CHANNELS; each takes one AICA voice. */
    uint32_t rate_hz; /* Sample rate, 2000..88200. */
    uint32_t format; /* AFX_STREAM_PCM16 or AFX_STREAM_ADPCM. */
    /* Ring length per channel in frames: a whole number of blocks, at least
     * 1024 frames and at most 65535 (the AICA's loop end is 16 bits). Zero
     * selects 16384. */
    uint32_t ring_frames;
} afx_stream_config_t;

typedef struct afx_stream afx_stream_t;

/* Allocates the rings (silent) and the flow. Channel 0 of two is panned left
 * and channel 1 right; any other count starts centred. */
int afx_stream_open(const afx_stream_config_t *config, afx_stream_t **out_stream);
/* Stops the stream and frees it. */
int afx_stream_close(afx_stream_t *stream);

/* Starts playing the ring from its beginning. Write first: whatever of the
 * ring is not written yet plays as silence after afx_stream_open(), and
 * after a stop as what the ring held before it. */
int afx_stream_start(afx_stream_t *stream);
/* Stops playing and discards what was written. The ring is not cleared. The
 * next start plays from the ring's beginning again. */
int afx_stream_stop(afx_stream_t *stream);

/* The calls from here to afx_stream_underruns() take no lock and do not
 * sleep, so they may be made from an interrupt handler such as a vertical
 * blank's. Make them for one stream from one context at a time. */

/* Frames afx_stream_write() accepts now. */
uint32_t afx_stream_space(afx_stream_t *stream);
/* Takes up to frames frames from channel_data[0..channels-1], one planar
 * buffer per channel in the stream's format, and returns the number taken
 * (afx_stream_space() at most), or a negative afx_result_t. The data is
 * copied; any alignment will do. An ADPCM stream takes frames in pairs. */
int afx_stream_write(afx_stream_t *stream, const void *const channel_data[], uint32_t frames);
/* As afx_stream_write(), but whole blocks may go to the ring from
 * channel_data itself, with no copy, when each buffer is 32-byte aligned and
 * the stream has nothing staged. The caller then leaves that data as it is
 * while afx_stream_lending() returns nonzero. */
int afx_stream_write_lent(afx_stream_t *stream, const void *const channel_data[], uint32_t frames);
/* Nonzero while a transfer reads data afx_stream_write_lent() was given. */
int afx_stream_lending(afx_stream_t *stream);
/* Moves staged data on towards the ring. afx_stream_write() does this too;
 * call it once a frame while nothing is written, so staged data still drains.
 * Returns 1 while data is staged or in transfer, 0 when all is in the ring. */
int afx_stream_poll(afx_stream_t *stream);
/* Pads the staged data with silence to a whole block, so a stream's last
 * frames reach the ring. */
int afx_stream_flush(afx_stream_t *stream);

/* Frames played since the start, to within a few milliseconds; zero while stopped. */
uint64_t afx_stream_played(afx_stream_t *stream);
/* Frames written that have not played yet, staged ones included. */
uint32_t afx_stream_queued(afx_stream_t *stream);
/* Times playing caught up with the written data. The ring then repeats old
 * data until new data arrives; writing resumes just ahead of the play position. */
uint32_t afx_stream_underruns(afx_stream_t *stream);

/* Linear gain 0..255 for all channels; kept across stop and start. */
int afx_stream_gain(afx_stream_t *stream, uint8_t gain);
/* One channel's pan: 0 is hard left, 16 centre, 31 hard right. */
int afx_stream_pan(afx_stream_t *stream, uint32_t channel, uint8_t pan);
/* The playing instance, for the afx_instance_* calls; zero while stopped. */
afx_instance_t afx_stream_instance(afx_stream_t *stream);

#ifdef __cplusplus
}
#endif

#endif
