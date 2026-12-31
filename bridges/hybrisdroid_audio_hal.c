/*
 * HybrisDroid Minimal PulseAudio Bridge HAL (Chapter 6)
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zero-dependency Android audio.primary HAL that streams 48 kHz, 16-bit stereo
 * PCM over /dev/socket/hybrisdroid_audio to the Sailfish host `hybrisdroid-audio`
 * daemon (which pipes straight into Sailfish PulseAudio / ohmd via `pacat`).
 *
 * Never blocks AudioFlinger if the host reader is disconnected.
 */

#define LOG_TAG "hybrisdroid-audio-hal"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <log/log.h>
#include <system/audio.h>

#define AUDIO_SOCK_PATH "/dev/socket/hybrisdroid_audio"
#define AUDIO_IN_SOCK_PATH "/dev/socket/hybrisdroid_audio_in"
#define DEFAULT_RATE 48000
#define DEFAULT_BUFFER_BYTES 1920
#define DEFAULT_IN_RATE 16000
#define DEFAULT_IN_BUFFER_BYTES 640

struct hd_audio_device {
    struct audio_hw_device dev;
    bool mic_mute;
    audio_mode_t mode;
};

struct hd_stream_in {
    struct audio_stream_in stream;
    struct hd_audio_device* dev;
    pthread_mutex_t lock;
    int in_fd;
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    uint64_t frames_read;
};

struct hd_stream_out {
    struct audio_stream_out stream;
    struct hd_audio_device* dev;
    pthread_mutex_t lock;
    int out_fd;
    uint32_t measured_latency_ms;
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    uint64_t written_frames;
    int64_t next_write_ns;
};

static int64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int ensure_connected(struct hd_stream_out* out) {
    if (out->out_fd >= 0) return out->out_fd;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, AUDIO_SOCK_PATH, sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    int sb = 8192;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof(sb));
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sb, sizeof(sb));
    out->out_fd = fd;
    ALOGI("Connected stream to %s (rate=%u)", AUDIO_SOCK_PATH, out->sample_rate);
    return fd;
}

static uint32_t out_get_sample_rate(const struct audio_stream* s) {
    return ((const struct hd_stream_out*)s)->sample_rate;
}
static int out_set_sample_rate(struct audio_stream* s, uint32_t r) { (void)s; (void)r; return 0; }
static size_t out_get_buffer_size(const struct audio_stream* s) { (void)s; return DEFAULT_BUFFER_BYTES; }
static audio_channel_mask_t out_get_channels(const struct audio_stream* s) {
    return ((const struct hd_stream_out*)s)->channel_mask;
}
static audio_format_t out_get_format(const struct audio_stream* s) {
    return ((const struct hd_stream_out*)s)->format;
}
static int out_set_format(struct audio_stream* s, audio_format_t f) { (void)s; (void)f; return 0; }
static int out_standby(struct audio_stream* s) {
    struct hd_stream_out* out = (struct hd_stream_out*)s;
    out->next_write_ns = 0;
    pthread_mutex_lock(&out->lock);
    if (out->out_fd >= 0) {
        close(out->out_fd);
        out->out_fd = -1;
    }
    pthread_mutex_unlock(&out->lock);
    return 0;
}
static int out_dump(const struct audio_stream* s, int fd) { (void)s; (void)fd; return 0; }
static int out_set_parameters(struct audio_stream* s, const char* kv) { (void)s; (void)kv; return 0; }
static char* out_get_parameters(const struct audio_stream* s, const char* keys) {
    (void)s; (void)keys; return strdup("");
}
static uint32_t out_get_latency(const struct audio_stream_out* s) {
    const struct hd_stream_out* out = (const struct hd_stream_out*)s;
    uint32_t lat = out->measured_latency_ms;
    return (lat >= 5 && lat <= 250) ? lat : 80;
}
static int out_set_volume(struct audio_stream_out* s, float l, float r) { (void)s; (void)l; (void)r; return -ENOSYS; }
static audio_devices_t out_get_device(const struct audio_stream* s) { (void)s; return AUDIO_DEVICE_OUT_SPEAKER; }
static int out_set_device(struct audio_stream* s, audio_devices_t d) { (void)s; (void)d; return 0; }
static int out_add_audio_effect(const struct audio_stream* s, effect_handle_t e) { (void)s; (void)e; return 0; }
static int out_remove_audio_effect(const struct audio_stream* s, effect_handle_t e) { (void)s; (void)e; return 0; }
static int out_get_render_position(const struct audio_stream_out* s, uint32_t* dsp_frames) {
    if (dsp_frames) *dsp_frames = (uint32_t)((const struct hd_stream_out*)s)->written_frames;
    return 0;
}
static int out_get_next_write_timestamp(const struct audio_stream_out* s, int64_t* ts) {
    (void)s; (void)ts; return -EINVAL;
}
static int out_get_presentation_position(const struct audio_stream_out* s, uint64_t* frames,
                                         struct timespec* timestamp) {
    const struct hd_stream_out* out = (const struct hd_stream_out*)s;
    uint64_t lat_ms = out->measured_latency_ms;
    if (lat_ms < 5 || lat_ms > 250) lat_ms = 80;
    uint64_t lat_frames = (lat_ms * out->sample_rate) / 1000ULL;
    if (frames) {
        *frames = out->written_frames > lat_frames ? (out->written_frames - lat_frames) : 0;
    }
    if (timestamp) clock_gettime(CLOCK_MONOTONIC, timestamp);
    return 0;
}
static int out_pause(struct audio_stream_out* s) {
    ((struct hd_stream_out*)s)->next_write_ns = 0;
    return 0;
}
static int out_resume(struct audio_stream_out* s) {
    ((struct hd_stream_out*)s)->next_write_ns = 0;
    return 0;
}
static int out_flush(struct audio_stream_out* s) {
    ((struct hd_stream_out*)s)->next_write_ns = 0;
    return 0;
}
static int out_drain(struct audio_stream_out* s, audio_drain_type_t type) {
    (void)s; (void)type; return 0;
}

static ssize_t out_write(struct audio_stream_out* stream, const void* buffer, size_t bytes) {
    struct hd_stream_out* out = (struct hd_stream_out*)stream;

    pthread_mutex_lock(&out->lock);
    int fd = ensure_connected(out);
    if (fd >= 0) {
        /* When Android enters AUDIO_MODE_RINGTONE (before NotificationManager
         * even posts the call notification), Sailfish voicecall-ui owns the
         * ringtone — send silence at 0.0 ms so no app can double-ring. */
        static const uint8_t zero_buf[4096] = {0};
        const bool ring_mute = (out->dev && out->dev->mode == AUDIO_MODE_RINGTONE);
        const uint8_t* p = (const uint8_t*)buffer;
        size_t sent = 0;
        int retries = 0;
        while (sent < bytes) {
            const uint8_t* src = ring_mute ? zero_buf : (p + sent);
            size_t chunk = bytes - sent;
            if (ring_mute && chunk > sizeof(zero_buf)) chunk = sizeof(zero_buf);
            ssize_t n = send(fd, src, chunk, MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n > 0) {
                sent += (size_t)n;
                retries = 0;
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                /* Wait for socket writability instead of dropping partial PCM frames
                 * (which shifts 4-byte stereo S16_LE alignment and causes harsh noise). */
                if (++retries > 5) {
                    /* If we already sent part of a 4-byte frame, finish it or close cleanly
                     * so the next write is guaranteed frame-aligned. */
                    if (sent % 4 != 0) {
                        close(out->out_fd);
                        out->out_fd = -1;
                    }
                    break;
                }
                struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
                if (poll(&pfd, 1, 15) < 0 && errno != EINTR) {
                    if (sent % 4 != 0) {
                        close(out->out_fd);
                        out->out_fd = -1;
                    }
                    break;
                }
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                close(out->out_fd);
                out->out_fd = -1;
                break;
            }
        }
        /* Pull any live measured latency (uint32_t ms) reported by the libpulse daemon */
        if (out->out_fd >= 0) {
            uint32_t lat_ms = 0;
            while (recv(fd, &lat_ms, sizeof(lat_ms), MSG_DONTWAIT) == (ssize_t)sizeof(lat_ms)) {
                if (lat_ms >= 5 && lat_ms <= 250) {
                    out->measured_latency_ms = lat_ms;
                }
            }
        }
    }
    pthread_mutex_unlock(&out->lock);

    /* Let PulseAudio pace connected streams directly off the hardware DMA clock
     * (removes double-pacing latency). Fall back to monotonic nanosleep() only
     * when the host daemon is disconnected so AudioFlinger never spins CPU. */
    uint64_t frames = bytes / 4;
    out->written_frames += frames;
    if (fd < 0 && frames > 0 && out->sample_rate > 0) {
        int64_t dur_ns = (int64_t)((frames * 1000000000ULL) / out->sample_rate);
        int64_t now = mono_ns();
        if (out->next_write_ns == 0 || now - out->next_write_ns > 200000000LL) {
            out->next_write_ns = now + dur_ns;
        } else {
            out->next_write_ns += dur_ns;
        }
        int64_t sleep_ns = out->next_write_ns - now;
        if (sleep_ns > 0) {
            struct timespec ts;
            ts.tv_sec = (time_t)(sleep_ns / 1000000000LL);
            ts.tv_nsec = (long)(sleep_ns % 1000000000LL);
            nanosleep(&ts, NULL);
        }
    }
    return (ssize_t)bytes;
}

static int adev_open_output_stream(struct audio_hw_device* dev, audio_io_handle_t handle,
                                   audio_devices_t devices, audio_output_flags_t flags,
                                   struct audio_config* config, struct audio_stream_out** stream_out,
                                   const char* address) {
    (void)handle; (void)devices; (void)flags; (void)address;
    struct hd_stream_out* out = (struct hd_stream_out*)calloc(1, sizeof(*out));
    if (!out) return -ENOMEM;

    out->dev = (struct hd_audio_device*)dev;
    pthread_mutex_init(&out->lock, NULL);
    out->out_fd = -1;
    out->measured_latency_ms = 80;
    /* Always match host hybrisdroid-audio-daemon (48 kHz stereo S16_LE);
     * AudioFlinger upmixes mono VOIP_RX / resamples 44.1 kHz automatically so
     * no stream can ever play at 2x speed / +1 octave pitch. */
    out->sample_rate = DEFAULT_RATE;
    out->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    out->format = AUDIO_FORMAT_PCM_16_BIT;

    out->stream.common.get_sample_rate = out_get_sample_rate;
    out->stream.common.set_sample_rate = out_set_sample_rate;
    out->stream.common.get_buffer_size = out_get_buffer_size;
    out->stream.common.get_channels = out_get_channels;
    out->stream.common.get_format = out_get_format;
    out->stream.common.set_format = out_set_format;
    out->stream.common.standby = out_standby;
    out->stream.common.dump = out_dump;
    out->stream.common.get_device = out_get_device;
    out->stream.common.set_device = out_set_device;
    out->stream.common.set_parameters = out_set_parameters;
    out->stream.common.get_parameters = out_get_parameters;
    out->stream.common.add_audio_effect = out_add_audio_effect;
    out->stream.common.remove_audio_effect = out_remove_audio_effect;
    out->stream.get_latency = out_get_latency;
    out->stream.set_volume = out_set_volume;
    out->stream.write = out_write;
    out->stream.get_render_position = out_get_render_position;
    out->stream.get_next_write_timestamp = out_get_next_write_timestamp;
    out->stream.get_presentation_position = out_get_presentation_position;
    out->stream.pause = out_pause;
    out->stream.resume = out_resume;
    out->stream.flush = out_flush;
    out->stream.drain = out_drain;

    if (config) {
        config->sample_rate = out->sample_rate;
        config->channel_mask = out->channel_mask;
        config->format = out->format;
    }
    *stream_out = &out->stream;
    return 0;
}

static void adev_close_output_stream(struct audio_hw_device* dev, struct audio_stream_out* stream) {
    (void)dev;
    if (!stream) return;
    struct hd_stream_out* out = (struct hd_stream_out*)stream;
    if (out->out_fd >= 0) close(out->out_fd);
    pthread_mutex_destroy(&out->lock);
    free(out);
}

static int adev_init_check(const struct audio_hw_device* dev) { (void)dev; return 0; }
static int adev_set_voice_volume(struct audio_hw_device* dev, float v) { (void)dev; (void)v; return 0; }
static int adev_set_master_volume(struct audio_hw_device* dev, float v) { (void)dev; (void)v; return -ENOSYS; }
static int adev_set_mode(struct audio_hw_device* dev, audio_mode_t m) {
    struct hd_audio_device* hd = (struct hd_audio_device*)dev;
    if (hd->mode != m) {
        hd->mode = m;
        ALOGI("adev_set_mode: %d", (int)m);
    }
    return 0;
}
static int adev_set_mic_mute(struct audio_hw_device* dev, bool state) {
    ((struct hd_audio_device*)dev)->mic_mute = state; return 0;
}
static int adev_get_mic_mute(const struct audio_hw_device* dev, bool* state) {
    if (state) *state = ((const struct hd_audio_device*)dev)->mic_mute; return 0;
}
static int adev_set_parameters(struct audio_hw_device* dev, const char* kv) { (void)dev; (void)kv; return 0; }
static char* adev_get_parameters(const struct audio_hw_device* dev, const char* keys) {
    (void)dev; (void)keys; return strdup("");
}
static size_t adev_get_input_buffer_size(const struct audio_hw_device* dev, const struct audio_config* cfg) {
    (void)dev; (void)cfg; return DEFAULT_IN_BUFFER_BYTES;
}

static int ensure_in_connected(struct hd_stream_in* in) {
    if (in->in_fd >= 0) return in->in_fd;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval tv;
    tv.tv_sec = 0;
    /* PulseAudio source.primary_input takes ~235ms to resume from SUSPENDED;
     * 600ms prevents cutting off the first read and inserting a zero glitch. */
    tv.tv_usec = 600000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, AUDIO_IN_SOCK_PATH, sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    int sb = 2048;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof(sb));
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sb, sizeof(sb));
    in->in_fd = fd;
    ALOGI("Connected to %s", AUDIO_IN_SOCK_PATH);
    return fd;
}

static uint32_t in_get_sample_rate(const struct audio_stream* s) {
    return ((const struct hd_stream_in*)s)->sample_rate;
}
static int in_set_sample_rate(struct audio_stream* s, uint32_t r) { (void)s; (void)r; return 0; }
static size_t in_get_buffer_size(const struct audio_stream* s) { (void)s; return DEFAULT_IN_BUFFER_BYTES; }
static audio_channel_mask_t in_get_channels(const struct audio_stream* s) {
    return ((const struct hd_stream_in*)s)->channel_mask;
}
static audio_format_t in_get_format(const struct audio_stream* s) {
    return ((const struct hd_stream_in*)s)->format;
}
static int in_set_format(struct audio_stream* s, audio_format_t f) { (void)s; (void)f; return 0; }
static int in_standby(struct audio_stream* s) {
    struct hd_stream_in* in = (struct hd_stream_in*)s;
    pthread_mutex_lock(&in->lock);
    if (in->in_fd >= 0) {
        close(in->in_fd);
        in->in_fd = -1;
    }
    pthread_mutex_unlock(&in->lock);
    return 0;
}
static int in_dump(const struct audio_stream* s, int fd) { (void)s; (void)fd; return 0; }
static int in_set_parameters(struct audio_stream* s, const char* kv) { (void)s; (void)kv; return 0; }
static char* in_get_parameters(const struct audio_stream* s, const char* keys) {
    (void)s; (void)keys; return strdup("");
}
static audio_devices_t in_get_device(const struct audio_stream* s) { (void)s; return AUDIO_DEVICE_IN_BUILTIN_MIC; }
static int in_set_device(struct audio_stream* s, audio_devices_t d) { (void)s; (void)d; return 0; }
static int in_add_audio_effect(const struct audio_stream* s, effect_handle_t e) { (void)s; (void)e; return 0; }
static int in_remove_audio_effect(const struct audio_stream* s, effect_handle_t e) { (void)s; (void)e; return 0; }
static int in_set_gain(struct audio_stream_in* s, float gain) { (void)s; (void)gain; return 0; }
static uint32_t in_get_input_frames_lost(struct audio_stream_in* s) { (void)s; return 0; }
static int in_get_capture_position(const struct audio_stream_in* s, int64_t* frames, int64_t* time) {
    struct timespec ts;
    if (frames) *frames = (int64_t)((const struct hd_stream_in*)s)->frames_read;
    if (time) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        *time = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    }
    return 0;
}
static ssize_t in_read(struct audio_stream_in* stream, void* buffer, size_t bytes) {
    struct hd_stream_in* in = (struct hd_stream_in*)stream;
    uint8_t* dst = (uint8_t*)buffer;
    size_t got = 0;

    if (in->dev->mic_mute) {
        memset(dst, 0, bytes);
        usleep((useconds_t)((bytes / 2) * 1000000ULL / in->sample_rate));
        in->frames_read += bytes / 2;
        return (ssize_t)bytes;
    }

    pthread_mutex_lock(&in->lock);
    int fd = ensure_in_connected(in);
    if (fd >= 0) {
        while (got < bytes) {
            ssize_t n = recv(fd, dst + got, bytes - got, 0);
            if (n > 0) {
                got += (size_t)n;
            } else if (n == 0) {
                close(in->in_fd);
                in->in_fd = -1;
                break;
            } else if (errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
    }
    pthread_mutex_unlock(&in->lock);

    if (got < bytes) {
        memset(dst + got, 0, bytes - got);
        if (got == 0) {
            usleep((useconds_t)((bytes / 2) * 1000000ULL / in->sample_rate));
        }
    }
    in->frames_read += bytes / 2;
    return (ssize_t)bytes;
}

static int adev_open_input_stream(struct audio_hw_device* dev, audio_io_handle_t h,
                                  audio_devices_t d, struct audio_config* cfg,
                                  struct audio_stream_in** stream_out, audio_input_flags_t f,
                                  const char* addr, audio_source_t src) {
    (void)h; (void)d; (void)f; (void)addr; (void)src;
    struct hd_stream_in* in = (struct hd_stream_in*)calloc(1, sizeof(*in));
    if (!in) return -ENOMEM;

    in->dev = (struct hd_audio_device*)dev;
    pthread_mutex_init(&in->lock, NULL);
    in->in_fd = -1;
    /* Always match host `parec --rate=16000 --channels=1`; AudioFlinger resamples if needed. */
    in->sample_rate = DEFAULT_IN_RATE;
    in->channel_mask = AUDIO_CHANNEL_IN_MONO;
    in->format = AUDIO_FORMAT_PCM_16_BIT;
    if (cfg) {
        cfg->sample_rate = in->sample_rate;
        cfg->channel_mask = in->channel_mask;
        cfg->format = in->format;
    }

    in->stream.common.get_sample_rate = in_get_sample_rate;
    in->stream.common.set_sample_rate = in_set_sample_rate;
    in->stream.common.get_buffer_size = in_get_buffer_size;
    in->stream.common.get_channels = in_get_channels;
    in->stream.common.get_format = in_get_format;
    in->stream.common.set_format = in_set_format;
    in->stream.common.standby = in_standby;
    in->stream.common.dump = in_dump;
    in->stream.common.get_device = in_get_device;
    in->stream.common.set_device = in_set_device;
    in->stream.common.set_parameters = in_set_parameters;
    in->stream.common.get_parameters = in_get_parameters;
    in->stream.common.add_audio_effect = in_add_audio_effect;
    in->stream.common.remove_audio_effect = in_remove_audio_effect;
    in->stream.set_gain = in_set_gain;
    in->stream.read = in_read;
    in->stream.get_input_frames_lost = in_get_input_frames_lost;
    in->stream.get_capture_position = in_get_capture_position;

    *stream_out = &in->stream;
    ALOGI("Opened input stream: %u Hz mono S16_LE -> %s", in->sample_rate, AUDIO_IN_SOCK_PATH);
    return 0;
}
static void adev_close_input_stream(struct audio_hw_device* dev, struct audio_stream_in* s) {
    (void)dev;
    if (!s) return;
    struct hd_stream_in* in = (struct hd_stream_in*)s;
    if (in->in_fd >= 0) close(in->in_fd);
    pthread_mutex_destroy(&in->lock);
    free(in);
}
static int adev_dump(const struct audio_hw_device* dev, int fd) { (void)dev; (void)fd; return 0; }
static int adev_close(hw_device_t* device) {
    free(device);
    return 0;
}

static int adev_open(const hw_module_t* module, const char* name, hw_device_t** device) {
    if (strcmp(name, AUDIO_HARDWARE_INTERFACE) != 0) return -EINVAL;
    struct hd_audio_device* adev = (struct hd_audio_device*)calloc(1, sizeof(*adev));
    if (!adev) return -ENOMEM;

    adev->dev.common.tag = HARDWARE_DEVICE_TAG;
    adev->dev.common.version = AUDIO_DEVICE_API_VERSION_2_0;
    adev->dev.common.module = (struct hw_module_t*)module;
    adev->dev.common.close = adev_close;

    adev->dev.init_check = adev_init_check;
    adev->dev.set_voice_volume = adev_set_voice_volume;
    adev->dev.set_master_volume = adev_set_master_volume;
    adev->dev.set_mode = adev_set_mode;
    adev->dev.set_mic_mute = adev_set_mic_mute;
    adev->dev.get_mic_mute = adev_get_mic_mute;
    adev->dev.set_parameters = adev_set_parameters;
    adev->dev.get_parameters = adev_get_parameters;
    adev->dev.get_input_buffer_size = adev_get_input_buffer_size;
    adev->dev.open_output_stream = adev_open_output_stream;
    adev->dev.close_output_stream = adev_close_output_stream;
    adev->dev.open_input_stream = adev_open_input_stream;
    adev->dev.close_input_stream = adev_close_input_stream;
    adev->dev.dump = adev_dump;

    *device = &adev->dev.common;
    ALOGI("HybrisDroid PulseAudio bridge HAL initialized");
    return 0;
}

static struct hw_module_methods_t hal_module_methods = {
    .open = adev_open,
};

struct audio_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = AUDIO_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = AUDIO_HARDWARE_MODULE_ID,
        .name = "HybrisDroid PulseAudio Bridge HAL",
        .author = "Hemanth",
        .methods = &hal_module_methods,
    },
};
