/*
 * HybrisDroid Native libpulse Audio Daemon
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Replaces Python + `su - defaultuser -c pacat/parec` with one persistent
 * libpulse connection:
 *  - Zero process-spawn delay when opening playback or mic streams
 *  - Direct pa_stream with tight ~25 ms playback buffer on sink.primary_output
 *  - Streams measured pa_stream_get_latency() (uint32_t ms) back to the HAL
 *    over the playback socket so Android A/V sync locks to real speaker latency
 *  - Drops root privileges immediately after binding the LXC UNIX sockets
 */

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <pulse/pulseaudio.h>

#define OUT_RATE 48000
#define OUT_CHANNELS 2
#define IN_RATE 16000
#define IN_CHANNELS 1
#define DEFAULT_UID 100000
#define DEFAULT_GID 100000
#define DEFAULT_PULSE_RUNTIME "/run/user/100000/pulse"
#define DEFAULT_XDG_RUNTIME "/run/user/100000"

static volatile sig_atomic_t g_running = 1;
static pa_threaded_mainloop *g_ml = NULL;
static pa_context *g_ctx = NULL;
static int g_out_srv = -1;
static int g_in_srv = -1;

static void on_sig(int sig) {
    (void)sig;
    g_running = 0;
    if (g_ml) pa_threaded_mainloop_signal(g_ml, 0);
}

static void ctx_state_cb(pa_context *c, void *userdata) {
    (void)c;
    (void)userdata;
    pa_threaded_mainloop_signal(g_ml, 0);
}

static void stream_state_cb(pa_stream *s, void *userdata) {
    (void)s;
    (void)userdata;
    pa_threaded_mainloop_signal(g_ml, 0);
}

static void stream_write_cb(pa_stream *s, size_t nbytes, void *userdata) {
    (void)s;
    (void)nbytes;
    (void)userdata;
    pa_threaded_mainloop_signal(g_ml, 0);
}

static int bind_unix_server(const char *path) {
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: socket(%s) failed: %s\n", path, strerror(errno));
        return -1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: bind(%s) failed: %s\n", path, strerror(errno));
        close(fd);
        return -1;
    }
    chmod(path, 0666);
    if (listen(fd, 4) != 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: listen(%s) failed: %s\n", path, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static bool connect_pulse(void) {
    pa_threaded_mainloop_lock(g_ml);
    g_ctx = pa_context_new(pa_threaded_mainloop_get_api(g_ml), "hybrisdroid-audio");
    if (!g_ctx) {
        pa_threaded_mainloop_unlock(g_ml);
        return false;
    }
    pa_context_set_state_callback(g_ctx, ctx_state_cb, NULL);
    if (pa_context_connect(g_ctx, NULL, PA_CONTEXT_NOFAIL, NULL) < 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: pa_context_connect failed: %s\n",
                pa_strerror(pa_context_errno(g_ctx)));
        pa_threaded_mainloop_unlock(g_ml);
        return false;
    }
    while (g_running) {
        pa_context_state_t st = pa_context_get_state(g_ctx);
        if (st == PA_CONTEXT_READY) {
            pa_threaded_mainloop_unlock(g_ml);
            fprintf(stderr, "hybrisdroid-audio-daemon: connected to PulseAudio\n");
            return true;
        }
        if (!PA_CONTEXT_IS_GOOD(st)) {
            fprintf(stderr, "hybrisdroid-audio-daemon: PulseAudio context failed (state=%d)\n", st);
            pa_threaded_mainloop_unlock(g_ml);
            return false;
        }
        pa_threaded_mainloop_wait(g_ml);
    }
    pa_threaded_mainloop_unlock(g_ml);
    return false;
}

static char g_playback_sink[128] = "";

static void sink_info_cb(pa_context *c, const pa_sink_info *info, int eol, void *userdata) {
    (void)c;
    (void)userdata;
    if (eol > 0) {
        pa_threaded_mainloop_signal(g_ml, 0);
        return;
    }
    if (info && info->name && strcmp(info->name, "sink.primary_output") == 0) {
        strncpy(g_playback_sink, info->name, sizeof(g_playback_sink) - 1);
    }
}

static void detect_playback_sink(void) {
    pa_threaded_mainloop_lock(g_ml);
    pa_operation *op = pa_context_get_sink_info_list(g_ctx, sink_info_cb, NULL);
    if (op) {
        while (g_running && pa_operation_get_state(op) == PA_OPERATION_RUNNING) {
            pa_threaded_mainloop_wait(g_ml);
        }
        pa_operation_unref(op);
    }
    pa_threaded_mainloop_unlock(g_ml);
    fprintf(stderr, "hybrisdroid-audio-daemon: playback sink=%s\n",
            g_playback_sink[0] ? g_playback_sink : "<default>");
}

static void set_low_latency_sockbuf(int fd, int sndbuf, int rcvbuf) {
    /* Linux doubles the requested value internally; cap tightly so the kernel
     * AF_UNIX buffer can never silently accumulate 1-2s of audio behind
     * PulseAudio's ~40ms pipeline. */
    if (sndbuf > 0) setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
    if (rcvbuf > 0) setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
}

static void handle_playback_conn(int conn) {
    /* 8192 B (doubled to 16 KB by Linux) caps queue at ~85 ms max: prevents
     * the old 1.2-2.4s default socket delay while giving enough jitter margin
     * to avoid underrun crackling on live VoIP calls. */
    set_low_latency_sockbuf(conn, 8192, 8192);
    pa_sample_spec ss = {
        .format = PA_SAMPLE_S16LE,
        .rate = OUT_RATE,
        .channels = OUT_CHANNELS,
    };
    pa_buffer_attr attr;
    attr.maxlength = (uint32_t)-1;
    attr.tlength = (uint32_t)pa_usec_to_bytes(40000, &ss);
    attr.prebuf = (uint32_t)pa_usec_to_bytes(20000, &ss);
    attr.minreq = (uint32_t)pa_usec_to_bytes(10000, &ss);
    attr.fragsize = (uint32_t)-1;

    pa_proplist *pl = pa_proplist_new();
    pa_proplist_sets(pl, PA_PROP_MEDIA_NAME, "HybrisDroid");
    pa_proplist_sets(pl, PA_PROP_APPLICATION_NAME, "hybrisdroid-audio");

    pa_threaded_mainloop_lock(g_ml);
    if (!g_ctx || pa_context_get_state(g_ctx) != PA_CONTEXT_READY) {
        pa_threaded_mainloop_unlock(g_ml);
        pa_proplist_free(pl);
        return;
    }
    pa_stream *s = pa_stream_new_with_proplist(g_ctx, "HybrisDroid", &ss, NULL, pl);
    pa_proplist_free(pl);
    if (!s) {
        pa_threaded_mainloop_unlock(g_ml);
        return;
    }
    pa_stream_set_state_callback(s, stream_state_cb, NULL);
    pa_stream_set_write_callback(s, stream_write_cb, NULL);

    pa_stream_flags_t flags = (pa_stream_flags_t)(
        PA_STREAM_ADJUST_LATENCY |
        PA_STREAM_AUTO_TIMING_UPDATE |
        PA_STREAM_INTERPOLATE_TIMING
    );
    const char *target_sink = g_playback_sink[0] ? g_playback_sink : NULL;
    if (pa_stream_connect_playback(s, target_sink, &attr, flags, NULL, NULL) < 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: playback connect failed: %s\n",
                pa_strerror(pa_context_errno(g_ctx)));
        pa_stream_unref(s);
        pa_threaded_mainloop_unlock(g_ml);
        return;
    }
    while (g_running) {
        pa_stream_state_t st = pa_stream_get_state(s);
        if (st == PA_STREAM_READY) break;
        if (!PA_STREAM_IS_GOOD(st)) {
            pa_stream_unref(s);
            pa_threaded_mainloop_unlock(g_ml);
            return;
        }
        pa_threaded_mainloop_wait(g_ml);
    }
    /* Detect sailfish xpolicy routing us onto sink.deep_buffer (109 ms+ sink,
     * 129 ms+ buffer = 238 ms total) instead of sink.primary_output (~30 ms). */
    const char *actual_sink = pa_stream_get_device_name(s);
    if (actual_sink && strstr(actual_sink, "deep_buffer") != NULL && g_playback_sink[0]) {
        uint32_t idx = pa_stream_get_index(s);
        pa_operation *mop = pa_context_move_sink_input_by_name(
            g_ctx, idx, g_playback_sink, NULL, NULL);
        if (mop) pa_operation_unref(mop);
        fprintf(stderr, "hybrisdroid-audio-daemon: moved stream #%u from %s -> %s\n",
                idx, actual_sink, g_playback_sink);
    }
    pa_threaded_mainloop_unlock(g_ml);
    fprintf(stderr, "hybrisdroid-audio-daemon: playback stream ready (sink=%s, tlength=%uB)\n",
            actual_sink ? actual_sink : "<unknown>", attr.tlength);

    uint8_t buf[4096];
    uint32_t last_sent_lat = 0;
    int chunks = 0;
    int last_move_chunk = -100;

    while (g_running) {
        ssize_t n = recv(conn, buf, sizeof(buf), 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        size_t off = 0;
        pa_threaded_mainloop_lock(g_ml);
        while (off < (size_t)n && g_running) {
            if (!PA_STREAM_IS_GOOD(pa_stream_get_state(s))) {
                off = (size_t)n;
                n = -1;
                break;
            }
            size_t avail = pa_stream_writable_size(s);
            if (avail == 0) {
                pa_threaded_mainloop_wait(g_ml);
                continue;
            }
            size_t chunk = (size_t)n - off;
            if (chunk > avail) chunk = avail;
            if (pa_stream_write(s, buf + off, chunk, NULL, 0, PA_SEEK_RELATIVE) < 0) {
                n = -1;
                break;
            }
            off += chunk;
        }
        /* Report real measured latency (ms) back to the HAL periodically,
         * and guard against xpolicy re-routing the stream to sink.deep_buffer. */
        if (n > 0 && (++chunks % 8 == 0)) {
            if (g_playback_sink[0] && (chunks - last_move_chunk >= 64)) {
                const char *cur_sink = pa_stream_get_device_name(s);
                if (cur_sink && strstr(cur_sink, "deep_buffer") != NULL) {
                    uint32_t idx = pa_stream_get_index(s);
                    pa_operation *mop = pa_context_move_sink_input_by_name(
                        g_ctx, idx, g_playback_sink, NULL, NULL);
                    if (mop) pa_operation_unref(mop);
                    last_move_chunk = chunks;
                    fprintf(stderr, "hybrisdroid-audio-daemon: re-moved stream #%u from %s -> %s\n",
                            idx, cur_sink, g_playback_sink);
                }
            }
            pa_usec_t usec = 0;
            int neg = 0;
            if (pa_stream_get_latency(s, &usec, &neg) == 0) {
                uint32_t lat_ms = neg ? 0 : (uint32_t)((usec + 500) / 1000);
                if (lat_ms < 5) lat_ms = 5;
                if (lat_ms > 250) lat_ms = 250;
                if (lat_ms != last_sent_lat) {
                    if (send(conn, &lat_ms, sizeof(lat_ms), MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(lat_ms)) {
                        last_sent_lat = lat_ms;
                    }
                }
            }
        }
        pa_threaded_mainloop_unlock(g_ml);
        if (n < 0) break;
    }

    pa_threaded_mainloop_lock(g_ml);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(g_ml);
    fprintf(stderr, "hybrisdroid-audio-daemon: playback stream closed\n");
}

static void handle_record_conn(int conn) {
    set_low_latency_sockbuf(conn, 2048, 2048);
    pa_sample_spec ss = {
        .format = PA_SAMPLE_S16LE,
        .rate = IN_RATE,
        .channels = IN_CHANNELS,
    };
    pa_buffer_attr attr;
    attr.maxlength = (uint32_t)-1;
    attr.tlength = (uint32_t)-1;
    attr.prebuf = (uint32_t)-1;
    attr.minreq = (uint32_t)-1;
    attr.fragsize = (uint32_t)pa_usec_to_bytes(20000, &ss);

    pa_proplist *pl = pa_proplist_new();
    pa_proplist_sets(pl, PA_PROP_MEDIA_NAME, "HybrisDroidMic");
    pa_proplist_sets(pl, PA_PROP_APPLICATION_NAME, "hybrisdroid-audio");

    pa_threaded_mainloop_lock(g_ml);
    if (!g_ctx || pa_context_get_state(g_ctx) != PA_CONTEXT_READY) {
        pa_threaded_mainloop_unlock(g_ml);
        pa_proplist_free(pl);
        return;
    }
    pa_stream *s = pa_stream_new_with_proplist(g_ctx, "HybrisDroidMic", &ss, NULL, pl);
    pa_proplist_free(pl);
    if (!s) {
        pa_threaded_mainloop_unlock(g_ml);
        return;
    }
    pa_stream_set_state_callback(s, stream_state_cb, NULL);
    pa_stream_set_read_callback(s, stream_write_cb, NULL);

    if (pa_stream_connect_record(s, "source.primary_input", &attr,
                                 PA_STREAM_ADJUST_LATENCY) < 0) {
        pa_stream_unref(s);
        pa_threaded_mainloop_unlock(g_ml);
        return;
    }
    while (g_running) {
        pa_stream_state_t st = pa_stream_get_state(s);
        if (st == PA_STREAM_READY) break;
        if (!PA_STREAM_IS_GOOD(st)) {
            pa_stream_unref(s);
            pa_threaded_mainloop_unlock(g_ml);
            return;
        }
        pa_threaded_mainloop_wait(g_ml);
    }
    pa_threaded_mainloop_unlock(g_ml);
    fprintf(stderr, "hybrisdroid-audio-daemon: mic stream ready (fragsize=%uB)\n", attr.fragsize);

    uint8_t *scratch = NULL;
    size_t scratch_cap = 0;

    while (g_running) {
        const void *data = NULL;
        size_t len = 0;
        pa_threaded_mainloop_lock(g_ml);
        if (!PA_STREAM_IS_GOOD(pa_stream_get_state(s))) {
            pa_threaded_mainloop_unlock(g_ml);
            break;
        }
        int r = pa_stream_peek(s, &data, &len);
        if (r < 0) {
            pa_threaded_mainloop_unlock(g_ml);
            break;
        }
        if (len == 0) {
            pa_threaded_mainloop_wait(g_ml);
            pa_threaded_mainloop_unlock(g_ml);
            continue;
        }
        /* Copy out (or zero-fill PulseAudio hole) and unlock BEFORE send() so
         * socket backpressure never stalls the PulseAudio mainloop. */
        if (len > scratch_cap) {
            uint8_t *nb = (uint8_t *)realloc(scratch, len);
            if (!nb) {
                pa_stream_drop(s);
                pa_threaded_mainloop_unlock(g_ml);
                break;
            }
            scratch = nb;
            scratch_cap = len;
        }
        if (data) {
            memcpy(scratch, data, len);
        } else {
            memset(scratch, 0, len);
        }
        pa_stream_drop(s);
        pa_threaded_mainloop_unlock(g_ml);

        bool ok = true;
        size_t sent = 0;
        while (sent < len) {
            ssize_t w = send(conn, scratch + sent, len - sent, MSG_NOSIGNAL);
            if (w > 0) {
                sent += (size_t)w;
            } else if (w < 0 && errno == EINTR) {
                continue;
            } else {
                ok = false;
                break;
            }
        }
        if (!ok) break;
    }

    free(scratch);
    pa_threaded_mainloop_lock(g_ml);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(g_ml);
    fprintf(stderr, "hybrisdroid-audio-daemon: mic stream closed\n");
}

static void *mic_thread(void *arg) {
    (void)arg;
    while (g_running) {
        int conn = accept(g_in_srv, NULL, NULL);
        if (conn < 0) {
            if (errno == EINTR) continue;
            break;
        }
        handle_record_conn(conn);
        close(conn);
    }
    return NULL;
}

static void *playback_worker(void *arg) {
    int conn = (int)(intptr_t)arg;
    handle_playback_conn(conn);
    close(conn);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <out_sock_path> <in_sock_path>\n", argv[0]);
        return 2;
    }
    const char *out_sock = argv[1];
    const char *in_sock = argv[2];

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    /* Bind LXC sockets while root, then drop to defaultuser for PulseAudio. */
    g_out_srv = bind_unix_server(out_sock);
    g_in_srv = bind_unix_server(in_sock);
    if (g_out_srv < 0 || g_in_srv < 0) {
        return 1;
    }

    if (geteuid() == 0) {
        if (setgid(DEFAULT_GID) != 0 || setuid(DEFAULT_UID) != 0) {
            fprintf(stderr, "hybrisdroid-audio-daemon: failed to drop privileges: %s\n",
                    strerror(errno));
            return 1;
        }
    }
    setenv("XDG_RUNTIME_DIR", DEFAULT_XDG_RUNTIME, 1);
    setenv("PULSE_RUNTIME_PATH", DEFAULT_PULSE_RUNTIME, 1);

    g_ml = pa_threaded_mainloop_new();
    if (!g_ml || pa_threaded_mainloop_start(g_ml) < 0) {
        fprintf(stderr, "hybrisdroid-audio-daemon: failed to start PulseAudio mainloop\n");
        return 1;
    }
    if (!connect_pulse()) {
        return 1;
    }
    detect_playback_sink();

    pthread_t mic_tid;
    pthread_create(&mic_tid, NULL, mic_thread, NULL);

    fprintf(stderr, "hybrisdroid-audio-daemon: listening on %s (mic: %s, multi-stream playback)\n", out_sock, in_sock);
    while (g_running) {
        int conn = accept(g_out_srv, NULL, NULL);
        if (conn < 0) {
            if (errno == EINTR) continue;
            break;
        }
        pthread_t ptid;
        pthread_attr_t pattr;
        pthread_attr_init(&pattr);
        pthread_attr_setdetachstate(&pattr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&ptid, &pattr, playback_worker, (void *)(intptr_t)conn) != 0) {
            close(conn);
        }
        pthread_attr_destroy(&pattr);
    }

    g_running = 0;
    shutdown(g_in_srv, SHUT_RDWR);
    pthread_join(mic_tid, NULL);

    pa_threaded_mainloop_stop(g_ml);
    if (g_ctx) {
        pa_context_disconnect(g_ctx);
        pa_context_unref(g_ctx);
    }
    pa_threaded_mainloop_free(g_ml);
    close(g_out_srv);
    close(g_in_srv);
    return 0;
}
