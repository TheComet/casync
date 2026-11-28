/* example5 demonstrates:
 *   1) Building a complete data processing pipeline using co-routines.
 */

#include "casync/casync.h"

#include <errno.h>
#include <fcntl.h>
#include <pulse/pulseaudio.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

#define ALIGNED(x) __attribute__((aligned(x)))
#define CONTAINER_OF(ptr, type, member)                                        \
    ({                                                                         \
        const typeof(((type*)0)->member)* __mptr = (ptr);                      \
        (type*)((char*)__mptr - offsetof(type, member));                       \
    })
#define N_ARR(a) (sizeof(a) / sizeof(*(a)))

/* -------------------------------------------------------------------------- */
__attribute__((format(printf, 1, 2))) static int log_err(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    return -1;
}

/* -------------------------------------------------------------------------- */
/* Makes the code just a little bit nicer */
static int yield_with_result(void)
{
    casync_yield();
    return casync_result();
}

/* -------------------------------------------------------------------------- */
/* A "signal" is used to communicate the state of buffers between tasks.
 * Tasks need to communicate in two directions:
 *    ___________                                    ___________
 *   | Producing | <----- need more data ---------- | Consuming |
 *   |  Task     |                                  |   Task    |
 *   |___________| ------ have data (or eof) -----> |___________|
 *
 * It functions very similarly to a semaphore, except that an additional piece
 * of information (EOF) is also part of the state.
 *
 * The consuming task will wait by yielding as long as the signal is in the "no
 * data" state. Eventually, the producing task will fill the buffer with data,
 * and change the signal to "data available". This will unblock the consuming
 * task. The producing task will then wait by yielding as long as the signal is
 * in the "data available" state. Once the consuming task is done with the data
 * in the buffer, it will change the signal back to the "no data" state. This
 * will unblock the producing task again, and the cycle begins anew.
 *
 * When the producing task has run out of data to produce, it will change the
 * signal to the "eof" state. Once a signal is in the "eof" state, it can never
 * change to anything else. State diagram:
 *         _________         ________________
 *        | no data | ----> | data available |
 *        |_________| <---- |________________|
 *             |
 *           __v__
 *          | eof |
 *          |____ |
 */
/* -------------------------------------------------------------------------- */

enum signal
{
    SIGNAL_NO_DATA,
    SIGNAL_DATA_AVAILABLE,
    SIGNAL_EOF
};

static int data_consumed(enum signal* s)
{
    return *s == SIGNAL_NO_DATA;
}
static int data_ready(enum signal* s)
{
    return *s == SIGNAL_DATA_AVAILABLE;
}
static void signal_data_ready(enum signal* s)
{
    if (*s == SIGNAL_NO_DATA)
        *s = SIGNAL_DATA_AVAILABLE;
}
static void signal_data_consumed(enum signal* s)
{
    if (*s == SIGNAL_DATA_AVAILABLE)
        *s = SIGNAL_NO_DATA;
}
static void signal_eof(enum signal* s)
{
    *s = SIGNAL_EOF;
}
static int signal_is_eof(enum signal* s)
{
    return *s == SIGNAL_EOF;
}

/* -------------------------------------------------------------------------- */
/* The decoding pipeline is split up into 6 tasks, plus a "dashboard" task that
 * prints out statistics as the pipeline operates.
 *       _____________      ____________      ______________
 *      | file_reader |    | compressor |    | decompressor |
 *      |             |--->|   (zlib)   |--->|   (zlib)     |---+
 *      |_____________|    |____________|    |______________|   |
 *                                                              |
 *  +-----------------------------------------------------------+
 *  |    _____________      ________       ______________         ___________
 *  |   | mp3_decoder |    | filter |     | audio output |       | dashboard |
 *  +-->|             |--->|        | --->| (pulseaudio) |       |           |
 *      |_____________|    |________|     |______________|       |___________|
 *
 * Data is moved through the pipeline in chunks. Tasks are synchronized with
 * each other using the aforementioned "signal" mechanism.
 *
 * Why are we compressing and immediately decompressing the data again? No
 * reason. This is only to make the pipeline more complex on purpose. To test
 * how it scales. */
/* -------------------------------------------------------------------------- */

struct ctx
{
    const char*   file_name;
    unsigned char file_chunk[4 * 1024];
    int           file_chunk_len;
    int           file_chunk_bytes;
    enum signal   file_chunk_sig;

    unsigned char compressed[16 * 1024];
    int           compressed_len;
    int           compressed_bytes;
    enum signal   compressed_sig;

    unsigned char mp3_data[16 * 1024];
    int           mp3_data_off;
    int           mp3_data_len;
    int           mp3_data_bytes;
    enum signal   mp3_data_sig;

    unsigned char pcm[MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(uint16_t)];
    int           pcm_len;
    int           pcm_off;
    int           pcm_bytes;
    enum signal   pcm_sig;
    enum signal   filt_pcm_sig;

    int audio_sample_rate;
    int audio_channels;

    pa_context*       pa_ctx;
    pa_mainloop_api*  pa_ml_api;
    pa_mainloop*      pa_ml;
    struct pa_stream* pa_stream;
    int               frames_counter;
};

/* -------------------------------------------------------------------------- */
static int file_reader(void* arg)
{
    struct ctx* c = arg;

    int fd = open(c->file_name, O_RDONLY, 0);
    if (fd < 0)
    {
        return log_err(
            "Failed to open file \"%s\": %s\n", c->file_name, strerror(errno));
    }

    while (yield_with_result() == 0)
    {
        if (data_ready(&c->file_chunk_sig))
            continue;

        c->file_chunk_len = read(fd, c->file_chunk, sizeof(c->file_chunk));
        if (c->file_chunk_len < 0)
            log_err(
                "Failed to read \"%s\": %s\n", c->file_name, strerror(errno));
        if (c->file_chunk_len <= 0)
            break;

        c->file_chunk_bytes += c->file_chunk_len;
        signal_data_ready(&c->file_chunk_sig);
    }

    signal_eof(&c->file_chunk_sig);

    close(fd);
    return c->file_chunk_len;
}

/* -------------------------------------------------------------------------- */
static int compressor(void* arg)
{
    z_stream    strm;
    int         rc, flush;
    struct ctx* c = arg;

    strm.zalloc = Z_NULL;
    strm.zfree = Z_NULL;
    strm.opaque = Z_NULL;
    rc = deflateInit(&strm, Z_DEFAULT_COMPRESSION);
    if (rc != Z_OK)
        return log_err("deflateInit() failed\n");

    flush = Z_NO_FLUSH;
    while (flush != Z_FINISH && yield_with_result() == 0)
    {
        if (data_consumed(&c->file_chunk_sig))
            continue;

        strm.avail_in = c->file_chunk_len;
        strm.next_in = c->file_chunk;
        if (signal_is_eof(&c->file_chunk_sig))
            flush = Z_FINISH;

        while (yield_with_result() == 0)
        {
            if (data_ready(&c->compressed_sig))
                continue;

            strm.avail_out = sizeof(c->compressed);
            strm.next_out = c->compressed;
            deflate(&strm, flush);
            c->compressed_len = sizeof(c->compressed) - strm.avail_out;
            if (c->compressed_len > 0)
                signal_data_ready(&c->compressed_sig);
            c->compressed_bytes += c->compressed_len;

            if (strm.avail_out)
                break;
        }

        signal_data_consumed(&c->file_chunk_sig);
    }

    signal_eof(&c->compressed_sig);

    deflateEnd(&strm);
    return 0;
}

/* -------------------------------------------------------------------------- */
static int decompressor(void* arg)
{
    int         rc, off;
    z_stream    strm;
    struct ctx* c = arg;

    strm.zalloc = Z_NULL;
    strm.zfree = Z_NULL;
    strm.opaque = Z_NULL;
    strm.avail_in = 0;
    strm.next_in = Z_NULL;
    if (inflateInit(&strm) != Z_OK)
        return log_err("inflateInit() failed\n");

    while (yield_with_result() == 0)
    {
        if (data_consumed(&c->compressed_sig))
            continue;

        strm.avail_in = c->compressed_len;
        strm.next_in = c->compressed;

        while (yield_with_result() == 0)
        {
            if (data_ready(&c->mp3_data_sig))
                continue;

            off = sizeof(c->mp3_data) - c->mp3_data_len;
            strm.avail_out = off;
            strm.next_out = c->mp3_data + c->mp3_data_len;
            rc = inflate(&strm, Z_NO_FLUSH);
            if (rc == Z_OK || rc == Z_STREAM_END)
            {
                c->mp3_data_bytes +=
                    sizeof(c->mp3_data) - c->mp3_data_len - strm.avail_out;

                c->mp3_data_len = sizeof(c->mp3_data) - strm.avail_out;
                signal_data_ready(&c->mp3_data_sig);
            }
            else
            {
                inflateEnd(&strm);
                return log_err("decompressor: error (%d)\n", rc);
            }

            if (strm.avail_out)
                break;
        }

        signal_data_consumed(&c->compressed_sig);

        if (rc == Z_STREAM_END)
            break;
    }

    signal_eof(&c->mp3_data_sig);

    inflateEnd(&strm);
    return 0;
}

/* -------------------------------------------------------------------------- */
static int decoder(void* arg)
{
    mp3dec_t            mp3d;
    mp3dec_frame_info_t info;
    int                 num_decoded_samples;
    struct ctx*         c = arg;
    int                 half = (int)sizeof(c->mp3_data) / 2;

    mp3dec_init(&mp3d);

    while (yield_with_result() == 0)
    {
        /* Need to keep 10 MP3 frames or about 16 kiB of MP3 data in the input
         * buffer at any point in time, The buffer is twice this size. */
        int ten_frames = 16 * 1024;
        if (c->mp3_data_len - c->mp3_data_off < half ||
            c->mp3_data_len < ten_frames)
        {
            signal_data_consumed(&c->mp3_data_sig);
        }

        /* Get rid of old data and make space for new data from time to time */
        if (c->mp3_data_off >= half)
        {
            memmove(
                c->mp3_data,
                c->mp3_data + c->mp3_data_off,
                c->mp3_data_len - c->mp3_data_off);
            c->mp3_data_len -= c->mp3_data_off;
            c->mp3_data_off = 0;
        }

        if (data_consumed(&c->mp3_data_sig) || data_ready(&c->pcm_sig))
            continue;

        do
        {
            num_decoded_samples = mp3dec_decode_frame(
                &mp3d,
                c->mp3_data + c->mp3_data_off,
                c->mp3_data_len - c->mp3_data_off,
                (int16_t*)c->pcm,
                &info);
            c->mp3_data_off += info.frame_bytes;
            c->pcm_len = num_decoded_samples * info.channels * sizeof(int16_t);
        } while (c->mp3_data_off < c->mp3_data_len && num_decoded_samples == 0);

        if (c->pcm_len > 0)
        {
            c->pcm_bytes += c->pcm_len;
            signal_data_ready(&c->pcm_sig);
        }

        if (info.frame_bytes > 0)
        {
            c->audio_sample_rate = info.hz;
            c->audio_channels = info.channels;
        }

        if (c->mp3_data_off >= c->mp3_data_len)
            break;
    }

    signal_eof(&c->pcm_sig);

    return 0;
}

/* -------------------------------------------------------------------------- */
#define Q 14
#define N 3
struct biquad_coeffs
{
    int16_t b0, b1, b2;
    int16_t a1, a2;
};
struct biquad_state
{
    int16_t history[N * 2 + 2];
    int16_t saved_fractions[N];
};
static int16_t filter_sample(
    int16_t                     input,
    struct biquad_state*        state,
    const struct biquad_coeffs* coeffs)
{
    int     i;
    int16_t output, frac;
    for (i = 0; i != N; ++i)
    {
        int32_t acc = state->saved_fractions[i];

        acc += coeffs[i].b0 * input;
        acc += coeffs[i].b1 * state->history[i * 2 + 0];
        acc += coeffs[i].b2 * state->history[i * 2 + 1];
        acc -= coeffs[i].a1 * state->history[i * 2 + 2];
        acc -= coeffs[i].a2 * state->history[i * 2 + 3];

        output = (int16_t)(acc / (1 << Q));
        frac = (int16_t)(acc - (output * (1 << Q)));

        state->history[i * 2 + 1] = state->history[i * 2 + 0];
        state->history[i * 2 + 0] = input;
        state->saved_fractions[i] = frac;

        input = output;
    }

    state->history[i * 2 + 1] = state->history[i * 2 + 0];
    state->history[i * 2 + 0] = input;

    return output;
}
static int filter(void* arg)
{
    int         s, frame_size;
    struct ctx* c = arg;

    struct biquad_state right_state = {0};
    struct biquad_state left_state = {0};

    static const struct biquad_coeffs lp[N] = {
        {502, 1005, 502, -22103, 7540},
        {502, 1005, 502, -23826, 9405},
        {502, 1005, 502, -27545, 13431},
    };

    static const struct biquad_coeffs hp[N] = {
        {16110, -32220, 16110, -31949, 15576},
        {16110, -32220, 16110, -32161, 15788},
        {16110, -32220, 16110, -32536, 16163},
    };

    while (c->audio_channels == 0)
    {
        if (yield_with_result())
            return 0;
    }
    frame_size = c->audio_channels * sizeof(int16_t);

    while (yield_with_result() == 0)
    {
        if (data_consumed(&c->pcm_sig) || data_ready(&c->filt_pcm_sig))
            continue;

        for (s = 0; s < c->pcm_len; s += frame_size)
        {
            int16_t* frame = (int16_t*)&c->pcm[s];
            frame[0] = filter_sample(frame[0], &left_state, lp);
            frame[1] = filter_sample(frame[1], &right_state, hp);
        }

        signal_data_ready(&c->filt_pcm_sig);

        if (signal_is_eof(&c->pcm_sig))
            break;
    }

    signal_eof(&c->filt_pcm_sig);

    return 0;
#undef Q
#undef N
}

/* -------------------------------------------------------------------------- */
static void mark_filt_pcm_buffer_used(void* arg)
{
    struct ctx* c = CONTAINER_OF(arg, struct ctx, pcm);
    signal_data_consumed(&c->filt_pcm_sig);
    signal_data_consumed(&c->pcm_sig);
}
static void stream_write_cb(pa_stream* s, size_t length, void* userdata)
{
    struct ctx* c = userdata;
    c->frames_counter += c->pcm_len / sizeof(uint16_t) / c->audio_channels;
    pa_stream_write(
        s, c->pcm, c->pcm_len, mark_filt_pcm_buffer_used, 0, PA_SEEK_RELATIVE);
    (void)length;
}
static void stream_state_cb(pa_stream* s, void* userdata)
{
    (void)userdata;

    switch (pa_stream_get_state(s))
    {
        case PA_STREAM_READY: break;
        case PA_STREAM_FAILED:
        case PA_STREAM_TERMINATED: break;
        default: break;
    }
}
static void context_state_cb(pa_context* pa_ctx, void* userdata)
{
    struct ctx* c = userdata;

    switch (pa_context_get_state(pa_ctx))
    {
        case PA_CONTEXT_READY: {
            pa_sample_spec ss = {
                .format = PA_SAMPLE_S16LE,
                .rate = c->audio_sample_rate,
                .channels = c->audio_channels};
            pa_buffer_attr attr = {
                .maxlength = (uint32_t)-1,
                .tlength = 8192, // ~46 ms
                .prebuf = 0,     // start immediately
                .minreq = 1024};

            c->pa_stream = pa_stream_new(pa_ctx, "casync audio", &ss, NULL);
            pa_stream_set_state_callback(c->pa_stream, stream_state_cb, c);
            pa_stream_set_write_callback(c->pa_stream, stream_write_cb, c);

            /* clang-format off */
            pa_stream_connect_playback(
                c->pa_stream,
                NULL, // default sink
                &attr,
                PA_STREAM_ADJUST_LATENCY | /* Honor buffer requests */
                PA_STREAM_INTERPOLATE_TIMING | /* Accurate latency tracking */
                PA_STREAM_AUTO_TIMING_UPDATE , /* Keep latency info fresh */
                /*PA_STREAM_EARLY_REQUESTS,*/ /* Ask for data earlier */
                NULL,
                NULL);
            /* clang-format on */
            break;
        }
        case PA_CONTEXT_FAILED:
        case PA_CONTEXT_TERMINATED: c->pa_ml_api->quit(c->pa_ml_api, 1); break;
        default: break;
    }
}
static int player(void* arg)
{
    struct ctx* c = arg;

    c->pa_stream = NULL;
    c->pa_ml = pa_mainloop_new();
    if (c->pa_ml == NULL)
    {
        log_err("pa_mainloop_new() failed\n");
        goto alloc_mainloop_failed;
    }

    c->pa_ml_api = pa_mainloop_get_api(c->pa_ml);
    c->pa_ctx = pa_context_new(c->pa_ml_api, "casync audio");
    if (c->pa_ctx == NULL)
    {
        log_err("pa_context_new() failed\n");
        goto alloc_ctx_failed;
    }

    while (c->audio_channels == 0 || c->audio_sample_rate == 0)
    {
        if (yield_with_result())
            goto context_connect_failed;
    }

    pa_context_set_state_callback(c->pa_ctx, context_state_cb, c);
    if (pa_context_connect(c->pa_ctx, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0)
    {
        log_err("pa_context_connect() failed\n");
        goto context_connect_failed;
    }

    while (yield_with_result() == 0)
    {
        if (data_consumed(&c->filt_pcm_sig))
            continue;

        pa_mainloop_prepare(c->pa_ml, 500);
        pa_mainloop_poll(c->pa_ml);
        pa_mainloop_dispatch(c->pa_ml);

        if (signal_is_eof(&c->filt_pcm_sig))
            break;
    }

    if (c->pa_stream != NULL)
        pa_stream_unref(c->pa_stream);
context_connect_failed:
    pa_context_unref(c->pa_ctx);
alloc_ctx_failed:
    pa_mainloop_free(c->pa_ml);
alloc_mainloop_failed:
    return 0;
}

/* -------------------------------------------------------------------------- */
static int dashboard(void* arg)
{
    int         i, all_done;
    struct ctx* c = arg;
    struct entry
    {
        const char*  name;
        enum signal* sig;
        const int*   value;
        const char*  unit;
    } table[] = {
        {"file_reader", &c->file_chunk_sig, &c->file_chunk_bytes, "Bytes"},
        {"compressor", &c->compressed_sig, &c->compressed_bytes, "Bytes"},
        {"decompressor", &c->mp3_data_sig, &c->mp3_data_bytes, "Bytes"},
        {"decoder", &c->pcm_sig, &c->pcm_bytes, "Bytes"},
        {"filter", &c->filt_pcm_sig, &c->pcm_bytes, "Bytes"},
        {"player", &c->filt_pcm_sig, &c->frames_counter, "Frames"},
    };

    while (yield_with_result() == 0)
    {
        for (i = 0; i != N_ARR(table); ++i)
        {
            const struct entry* e = &table[i];
            printf("\033[%d;1H\033[2K", i + 1);
            printf("%20s : %d %s", e->name, *e->value, e->unit);
            if (signal_is_eof(e->sig))
                printf(" (done)");
        }
        fflush(stdout);

        all_done = 1;
        for (i = 0; i != N_ARR(table); ++i)
            if (!signal_is_eof(table[i].sig))
                all_done = 0;
        if (all_done)
            break;
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
int main(int argc, char* argv[])
{
    static unsigned char stacks[1024 * 256][7] ALIGNED(16);
    struct ctx           ctx = {};

    if (argc < 2)
        return log_err("Usage: %s <mp3 file>\n", argv[0]);

    ctx.file_name = argv[1];

    /* clang-format off */
    return casync_gather_static(
        casync_stack_pool_init_linear(stacks,
            sizeof(stacks)/sizeof(*stacks),
            sizeof(*stacks)/sizeof(**stacks)),
        file_reader, &ctx,
        compressor, &ctx,
        decompressor, &ctx,
        decoder, &ctx,
        filter, &ctx,
        player, &ctx,
        dashboard, &ctx,
        NULL);
    /* clang-format on */
}
