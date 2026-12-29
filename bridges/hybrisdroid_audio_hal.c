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
#define DEFAULT_RATE 48000
#define DEFAULT_BUFFER_BYTES 4096

struct hd_audio_device {
    struct audio_hw_device dev;
    pthread_mutex_t lock;
    int out_fd;
    bool mic_mute;
};

struct hd_stream_out {
    struct audio_stream_out stream;
    struct hd_audio_device* dev;
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    uint64_t written_frames;
};

static int ensure_connected(struct hd_audio_device* dev) {
    if (dev->out_fd >= 0) return dev->out_fd;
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
    dev->out_fd = fd;
    ALOGI("Connected to %s", AUDIO_SOCK_PATH);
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
    struct hd_audio_device* dev = out->dev;
    pthread_mutex_lock(&dev->lock);
    if (dev->out_fd >= 0) {
        close(dev->out_fd);
        dev->out_fd = -1;
    }
    pthread_mutex_unlock(&dev->lock);
    return 0;
}
static int out_dump(const struct audio_stream* s, int fd) { (void)s; (void)fd; return 0; }
static int out_set_parameters(struct audio_stream* s, const char* kv) { (void)s; (void)kv; return 0; }
static char* out_get_parameters(const struct audio_stream* s, const char* keys) {
    (void)s; (void)keys; return strdup("");
}
static uint32_t out_get_latency(const struct audio_stream_out* s) { (void)s; return 25; }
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
    if (frames) *frames = ((const struct hd_stream_out*)s)->written_frames;
    if (timestamp) clock_gettime(CLOCK_MONOTONIC, timestamp);
    return 0;
}
static int out_pause(struct audio_stream_out* s) { (void)s; return 0; }
static int out_resume(struct audio_stream_out* s) { (void)s; return 0; }
static int out_flush(struct audio_stream_out* s) { (void)s; return 0; }
static int out_drain(struct audio_stream_out* s, audio_drain_type_t type) {
    (void)s; (void)type; return 0;
}

static ssize_t out_write(struct audio_stream_out* stream, const void* buffer, size_t bytes) {
    struct hd_stream_out* out = (struct hd_stream_out*)stream;
    struct hd_audio_device* dev = out->dev;

    pthread_mutex_lock(&dev->lock);
    int fd = ensure_connected(dev);
    if (fd >= 0) {
        ssize_t n = send(fd, buffer, bytes, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close(dev->out_fd);
            dev->out_fd = -1;
        }
    }
    pthread_mutex_unlock(&dev->lock);

    /* Pace writes slightly under real-time (~19ms for 4096 bytes @ 48kHz stereo s16le)
     * so AudioFlinger never spins or builds backlog inside PulseAudio. */
    uint64_t frames = bytes / 4;
    out->written_frames += frames;
    if (frames > 0 && out->sample_rate > 0) {
        usleep((useconds_t)((frames * 900000ULL) / out->sample_rate));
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
    out->sample_rate = config && config->sample_rate ? config->sample_rate : DEFAULT_RATE;
    out->channel_mask = config && config->channel_mask ? config->channel_mask : AUDIO_CHANNEL_OUT_STEREO;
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
    free(stream);
}

static int adev_init_check(const struct audio_hw_device* dev) { (void)dev; return 0; }
static int adev_set_voice_volume(struct audio_hw_device* dev, float v) { (void)dev; (void)v; return 0; }
static int adev_set_master_volume(struct audio_hw_device* dev, float v) { (void)dev; (void)v; return -ENOSYS; }
static int adev_set_mode(struct audio_hw_device* dev, audio_mode_t m) { (void)dev; (void)m; return 0; }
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
    (void)dev; (void)cfg; return DEFAULT_BUFFER_BYTES;
}
static int adev_open_input_stream(struct audio_hw_device* dev, audio_io_handle_t h,
                                  audio_devices_t d, struct audio_config* c,
                                  struct audio_stream_in** s, audio_input_flags_t f,
                                  const char* a, audio_source_t src) {
    (void)dev; (void)h; (void)d; (void)c; (void)s; (void)f; (void)a; (void)src; return -ENOSYS;
}
static void adev_close_input_stream(struct audio_hw_device* dev, struct audio_stream_in* s) {
    (void)dev; (void)s;
}
static int adev_dump(const struct audio_hw_device* dev, int fd) { (void)dev; (void)fd; return 0; }
static int adev_close(hw_device_t* device) {
    struct hd_audio_device* adev = (struct hd_audio_device*)device;
    if (adev->out_fd >= 0) close(adev->out_fd);
    pthread_mutex_destroy(&adev->lock);
    free(adev);
    return 0;
}

static int adev_open(const hw_module_t* module, const char* name, hw_device_t** device) {
    if (strcmp(name, AUDIO_HARDWARE_INTERFACE) != 0) return -EINVAL;
    struct hd_audio_device* adev = (struct hd_audio_device*)calloc(1, sizeof(*adev));
    if (!adev) return -ENOMEM;

    pthread_mutex_init(&adev->lock, NULL);
    adev->out_fd = -1;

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
