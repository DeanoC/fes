// SPDX-License-Identifier: MIT
// Read completed native VGA frames from a running DE10 pc386 diagnostic.
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../image/kernel/fes-window/fes_window.h"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error The DE10 capture window and native stream are little-endian.
#endif

enum {
    SLOT_COUNT = 3,
    SLOT_BYTES = 2 * 1024 * 1024,
    TRAILER = SLOT_BYTES - 64,
    STRIDE = 3200,
    MAX_WIDTH = 800,
    MAX_HEIGHT = 600,
    VIEW_BYTES = SLOT_COUNT * SLOT_BYTES,
    WINDOW_OFFSET = 0x00a00000,
    AUDIO_SLOTS = 64,
    AUDIO_SLOT_BYTES = 1024,
    AUDIO_SAMPLES = 256,
    AUDIO_HEAD = AUDIO_SLOTS * AUDIO_SLOT_BYTES,
    AUDIO_VIEW_BYTES = AUDIO_HEAD + 4096,
    AUDIO_FIXTURE_OFFSET = 0x605000,
};

static const off_t window_base = 0x30a00000;
static const off_t audio_base = 0x31005000;
static const uint32_t magic = 0x31435646;  // FVC1
static const uint32_t audio_magic = 0x314d4350;  // PCM1
static const uint64_t clock_hz = 61440000;
static const uint64_t second = 1000000000;

struct frame {
    volatile const uint32_t *slot;
    volatile const uint32_t *trailer;
    unsigned index;
    uint32_t sequence;
    unsigned width, height;
    uint64_t ticks;
    uint32_t crc;
};

struct stage {
    uint64_t calls, total_ns, max_ns;
};

struct profile {
    struct stage select, cache_map, copy, cache_revoke, crc, video_send, audio;
    uint64_t start, first_valid, last_valid, first_pts, last_pts;
    uint64_t copied_bytes, sent_bytes, sequence_gaps;
    unsigned valid, sent, token_failures, crc_failures;
};

struct video_view {
    void *uncached;
    void *trailer_maps[SLOT_COUNT];
    volatile const uint32_t *slots[SLOT_COUNT], *trailers[SLOT_COUNT];
    size_t page;
    int cache_device;
};

static uint32_t crc_table[8][256];

static void init_crc(void)
{
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t crc = i;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        crc_table[0][i] = crc;
    }
    for (unsigned table = 1; table < 8; ++table) {
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t previous = crc_table[table - 1][i];
            crc_table[table][i] = (previous >> 8) ^ crc_table[0][previous & 255];
        }
    }
}

static uint32_t crc32(const uint32_t *words, size_t count)
{
    uint32_t crc = UINT32_MAX;
    for (; count >= 2; words += 2, count -= 2) {
        uint32_t first = crc ^ words[0];
        uint32_t second_word = words[1];
        crc = crc_table[7][first & 255] ^ crc_table[6][(first >> 8) & 255] ^
              crc_table[5][(first >> 16) & 255] ^ crc_table[4][first >> 24] ^
              crc_table[3][second_word & 255] ^ crc_table[2][(second_word >> 8) & 255] ^
              crc_table[1][(second_word >> 16) & 255] ^ crc_table[0][second_word >> 24];
    }
    if (count) {
        crc ^= *words;
        crc = crc_table[3][crc & 255] ^ crc_table[2][(crc >> 8) & 255] ^
              crc_table[1][(crc >> 16) & 255] ^ crc_table[0][crc >> 24];
    }
    return ~crc;
}

static uint64_t now_ns(void)
{
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) {
        perror("clock_gettime");
        exit(1);
    }
    return (uint64_t)value.tv_sec * second + (uint64_t)value.tv_nsec;
}

static uint64_t ticks_to_ns(uint64_t ticks)
{
    return ticks / clock_hz * second + ticks % clock_hz * second / clock_hz;
}

static void record_stage(struct stage *stage, uint64_t elapsed)
{
    ++stage->calls;
    stage->total_ns += elapsed;
    if (elapsed > stage->max_ns)
        stage->max_ns = elapsed;
}

static void print_stage(const char *name, const struct stage *stage)
{
    fprintf(stderr, ",\"%s\":{\"calls\":%" PRIu64 ",\"total_ns\":%" PRIu64
            ",\"max_ns\":%" PRIu64 "}", name, stage->calls, stage->total_ns, stage->max_ns);
}

static void report_profile(const struct profile *p, bool discard_video, int status)
{
    uint64_t end = now_ns();
    uint64_t wall = end - p->start;
    uint64_t tail = end - (p->valid ? p->last_valid : p->start);
    fprintf(stderr, "{\"profile\":\"pc386-capture-v1\",\"status\":%d,\"discard_video\":%s,"
            "\"wall_ns\":%" PRIu64 ",\"valid_fps\":%.3f,\"tail_since_last_valid_ns\":%" PRIu64
            ",\"valid_frames\":%u,\"sent_frames\":%u,\"sequence_gaps\":%" PRIu64
            ",\"copy_bytes\":%" PRIu64 ",\"video_payload_bytes_sent\":%" PRIu64
            ",\"token_failures\":%u,\"crc_failures\":%u,\"first_pts_ns\":%" PRIu64
            ",\"last_pts_ns\":%" PRIu64 ",\"validated_interval_ns\":%" PRIu64,
            status, discard_video ? "true" : "false", wall, wall ? (double)p->valid * second / wall : 0.0,
            tail, p->valid, p->sent, p->sequence_gaps, p->copied_bytes, p->sent_bytes,
            p->token_failures, p->crc_failures, p->first_pts, p->last_pts, p->last_valid - p->first_valid);
    print_stage("select", &p->select);
    print_stage("cache_map", &p->cache_map);
    print_stage("copy_and_token", &p->copy);
    print_stage("cache_revoke", &p->cache_revoke);
    print_stage("video_crc", &p->crc);
    print_stage("video_send", &p->video_send);
    print_stage("audio_service", &p->audio);
    fputs("}\n", stderr);
}

static void window_fence(void)
{
#if defined(__arm__)
    // Order reads against the FPGA through the SoC interconnect as well as
    // other CPU cores in the HPS.
    __asm__ volatile("dmb sy" ::: "memory");
#else
    atomic_thread_fence(memory_order_seq_cst);
#endif
}

static uint32_t sequence_distance(uint32_t from, uint32_t to)
{
    // The FPGA increments a 32-bit token and skips zero on wrap.
    return to >= from ? to - from : UINT32_MAX - from + to;
}

static bool newer(uint32_t sequence, uint32_t previous)
{
    return sequence != 0 && (previous == 0 ||
           (sequence != previous && sequence_distance(previous, sequence) <= UINT32_MAX / 2));
}

static struct frame choose_frame(const struct video_view *view,
                                 const uint32_t initial[SLOT_COUNT], uint32_t last,
                                 bool source_rate)
{
    struct frame newest = {0};
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        volatile const uint32_t *trailer = view->trailers[i];
        const uint32_t sequence = trailer[0];
        bool next = source_rate && last != 0 && sequence_distance(last, sequence) == 1;
        if (sequence == initial[i] || !newer(sequence, last) ||
            (!next && !newer(sequence, newest.sequence)))
            continue;
        window_fence();
        const uint32_t dimensions = trailer[1];
        const uint32_t low_ticks = trailer[2];
        const uint32_t high_ticks = trailer[3];
        if (trailer[4] != magic)
            continue;
        unsigned width = dimensions & 0xffffu;
        unsigned height = dimensions >> 16;
        if (width && width <= MAX_WIDTH && height && height <= MAX_HEIGHT) {
            newest = (struct frame){view->slots[i], trailer, i, sequence, width, height,
                                    (uint64_t)high_ticks << 32 | low_ticks, trailer[5]};
            if (next)
                break;
        }
    }
    return newest;
}

static void copy_uncached(struct frame frame, uint32_t *pixels)
{
    // Keep the loads aligned and ordered on the noncached ARM mapping. The
    // FPGA invalidates the slot before reusing it and commits its new token
    // only after the final pixel. A slow read can lose a frame without tying
    // up the FPGA or exposing a partial copy to the encoder.
    uint32_t *out = pixels;
    for (unsigned y = 0; y < frame.height; ++y) {
        volatile const uint32_t *row = frame.slot + y * (STRIDE / 4);
        unsigned words = frame.width;
#if defined(__arm__)
        // The DDR slots and stride are 32-byte aligned, so an eight-word
        // load cannot cross a page. The packed destination stays word-aligned
        // even in odd-width VGA modes.
        while (words >= 8) {
            __asm__ volatile("ldmia %0!, {r2-r9}\n\tstmia %1!, {r2-r9}"
                             : "+&r"(row), "+&r"(out) :
                             : "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "memory");
            words -= 8;
        }
#endif
        while (words--)
            *out++ = *row++;
    }
}

static int copy_frame(const struct video_view *view, struct frame frame,
                      uint32_t *pixels, struct profile *profile)
{
    uint64_t started = profile ? now_ns() : 0;
    size_t row_bytes = frame.width * sizeof(*pixels);
    struct fes_window_grant grant = {.fd = -1};
    const unsigned char *cached = NULL;
    if (view->cache_device >= 0) {
        size_t span = (frame.height - 1) * STRIDE + row_bytes;
        grant.offset = WINDOW_OFFSET + frame.index * SLOT_BYTES;
        grant.length = (span + view->page - 1) & ~(view->page - 1);
        if (ioctl(view->cache_device, FES_WINDOW_GRANT, &grant) < 0) {
            perror("pc386 capture: allocate cached pixel grant");
            return -1;
        }
        cached = mmap(NULL, grant.length, PROT_READ, MAP_SHARED, grant.fd, 0);
        if (cached == MAP_FAILED) {
            perror("pc386 capture: mmap cached pixel grant");
            close(grant.fd);
            return -1;
        }
        if (profile) {
            uint64_t end = now_ns();
            record_stage(&profile->cache_map, end - started);
            started = end;
        }
        unsigned char *out = (unsigned char *)pixels;
        for (unsigned y = 0; y < frame.height; ++y) {
            memcpy(out, cached + y * STRIDE, row_bytes);
            out += row_bytes;
        }
    } else copy_uncached(frame, pixels);
    window_fence();
    bool token_matches = frame.trailer[0] == frame.sequence;
    if (profile) {
        uint64_t end = now_ns();
        record_stage(&profile->copy, end - started);
        profile->copied_bytes += row_bytes * frame.height;
        profile->token_failures += !token_matches;
        started = end;
    }
    if (cached) {
        // Remove the CPU mapping and synchronously flush its clean lines before
        // acquiring another version of this pixel range. The metadata pages
        // are separate and only mapped as noncached.
        int revoked = ioctl(grant.fd, FES_WINDOW_REVOKE);
        if (revoked < 0)
            perror("pc386 capture: revoke cached pixel grant");
        munmap((void *)cached, grant.length);
        close(grant.fd);
        if (revoked < 0)
            return -1;
        if (profile) {
            uint64_t end = now_ns();
            record_stage(&profile->cache_revoke, end - started);
            started = end;
        }
    }
    if (!token_matches)
        return 0;
    bool matches = crc32(pixels, frame.width * frame.height) == frame.crc;
    if (profile) {
        record_stage(&profile->crc, now_ns() - started);
        profile->crc_failures += !matches;
    }
    return matches;
}

static int send_bytes(const void *data, size_t count, uint64_t deadline)
{
    const unsigned char *next = data;
    while (count != 0) {
        const uint64_t now = now_ns();
        if (now >= deadline) {
            errno = ETIMEDOUT;
            return -1;
        }
        ssize_t written = write(STDOUT_FILENO, next, count);
        if (written > 0) {
            next += written;
            count -= (size_t)written;
        } else if (written < 0 && errno == EAGAIN) {
            struct pollfd output = {.fd = STDOUT_FILENO, .events = POLLOUT};
            int milliseconds = (int)((deadline - now + 999999) / 1000000);
            if (poll(&output, 1, milliseconds) < 0 && errno != EINTR)
                return -1;
        } else if (written >= 0 || errno != EINTR) {
            return -1;
        }
    }
    return 0;
}

static int send_record(const char *kind, unsigned width, unsigned height,
                       uint64_t sequence, uint64_t ticks, const void *payload, size_t bytes,
                       uint64_t limit)
{
    uint64_t pts = ticks_to_ns(ticks);
    unsigned char header[24] = {0, 0, 0, 0, width & 255, width >> 8, height & 255, height >> 8};
    memcpy(header, kind, 4);
    memcpy(header + 8, &sequence, sizeof(sequence));
    memcpy(header + 16, &pts, sizeof(pts));
    uint64_t deadline = now_ns() + 2 * second;
    if (deadline > limit)
        deadline = limit;
    if (send_bytes(header, sizeof(header), deadline) != 0)
        return -1;
    return send_bytes(payload, bytes, deadline);
}

// 1 means the head advertises a block whose payload is not yet readable.
static int send_audio(volatile const uint32_t *audio, uint32_t initial, uint32_t *last,
                      uint64_t *reported,
                      uint64_t limit)
{
    volatile const uint32_t *head = audio + AUDIO_HEAD / 4;
    uint32_t newest = head[0];
    if (newest == 0 || (*last == 0 && newest == initial) || newest == *last || head[1] != audio_magic)
        return 0;
    if (*last && sequence_distance(*last, newest) > AUDIO_SLOTS) {
        fputs("pc386 capture: audio ring reset or overran\n", stderr);
        return -1;
    }
    uint32_t sequence = *last == 0 ? newest : *last == UINT32_MAX ? 1 : *last + 1;
    while (true) {
        volatile const uint32_t *slot = audio + ((sequence - 1) % AUDIO_SLOTS) * (AUDIO_SLOT_BYTES / 4);
        if (slot[0] != sequence)
            return 1;
        window_fence();
        if (slot[1] != audio_magic || slot[5] != 48000)
            return 1;
        uint32_t low_ticks = slot[2];
        uint64_t ticks = (uint64_t)slot[3] << 32 | low_ticks;
        uint32_t crc = slot[6];
        uint32_t pcm[AUDIO_SAMPLES / 2];
        for (unsigned i = 0; i < AUDIO_SAMPLES / 2; ++i)
            pcm[i] = slot[16 + i];
        window_fence();
        if (slot[0] != sequence || crc32(pcm, AUDIO_SAMPLES / 2) != crc)
            return 1;
        uint64_t next_reported = *reported + sequence_distance(*last, sequence);
        if (send_record("FAC1", AUDIO_SAMPLES, 0, next_reported, ticks, pcm, sizeof(pcm), limit) != 0) {
            perror("pc386 capture: write audio stream");
            return -1;
        }
        *last = sequence;
        *reported = next_reported;
        if (sequence == newest)
            return 0;
        sequence = sequence == UINT32_MAX ? 1 : sequence + 1;
    }
}

static int service_audio(volatile const uint32_t *audio, uint32_t initial, uint32_t *last,
                         uint64_t *reported, uint64_t limit, struct profile *profile)
{
    uint64_t started = profile ? now_ns() : 0;
    int result = send_audio(audio, initial, last, reported, limit);
    if (profile)
        record_stage(&profile->audio, now_ns() - started);
    return result;
}

static int run(const struct video_view *view, volatile const uint32_t *audio,
               uint32_t *pixels, bool single,
               unsigned seconds, unsigned fps, bool source_rate,
               bool discard_video, struct profile *profile)
{
    uint32_t initial[SLOT_COUNT];
    for (unsigned i = 0; i < SLOT_COUNT; ++i)
        initial[i] = view->trailers[i][0];
    uint32_t initial_audio = audio ? audio[AUDIO_HEAD / 4] : 0;
    uint32_t last_audio = 0;
    uint64_t audio_sequence = 0, video_sequence = 0;

    uint64_t deadline = UINT64_MAX;
    uint64_t last_progress = now_ns();
    const uint64_t limit = last_progress + (seconds + 4) * second;
    uint64_t next_sample = last_progress;
    uint64_t last_tick = 0;
    uint32_t last = 0;
    unsigned frames = 0, discarded = 0;
    const struct timespec pause = {.tv_nsec = 500000};
    for (;;) {
        const uint64_t now = now_ns();
        if (now - last_progress >= 2 * second) {
            fputs("pc386 capture: no fresh complete frame for two seconds\n", stderr);
            return 1;
        }
        if (now >= deadline)
            break;
        if (audio && service_audio(audio, initial_audio, &last_audio, &audio_sequence, limit, profile) < 0)
            return 1;
        if (now >= next_sample) {
            uint64_t started = profile ? now_ns() : 0;
            struct frame frame = choose_frame(view, initial, last, source_rate);
            if (profile)
                record_stage(&profile->select, now_ns() - started);
            if (frame.sequence != 0) {
                int copied = copy_frame(view, frame, pixels, profile);
                if (copied < 0)
                    return 1;
                if (copied == 0) {
                    ++discarded;
                } else {
                    if (last != 0 && frame.ticks <= last_tick) {
                        fputs("pc386 capture: frame clock moved backwards\n", stderr);
                        return 1;
                    }
                    uint32_t advance = sequence_distance(last, frame.sequence);
                    video_sequence += advance;
                    last = frame.sequence;
                    last_tick = frame.ticks;
                    last_progress = now_ns();
                    if (profile) {
                        profile->last_pts = ticks_to_ns(frame.ticks);
                        profile->last_valid = last_progress;
                        if (profile->valid == 0) {
                            profile->first_valid = last_progress;
                            profile->first_pts = profile->last_pts;
                        } else profile->sequence_gaps += advance - 1;
                        ++profile->valid;
                    }
                    // Set the sampling deadline from the source rather than
                    // the copying time, which varies with DDR contention.
                    if (!source_rate)
                        next_sample = now + second / fps;
                    if (frames++ == 0)
                        deadline = last_progress + seconds * second;
                    if (!discard_video) {
                        size_t bytes = frame.width * frame.height * sizeof(*pixels);
                        int sent = send_record("FVC1", frame.width, frame.height, video_sequence,
                                               frame.ticks, pixels, bytes, limit);
                        if (profile) {
                            record_stage(&profile->video_send, now_ns() - last_progress);
                            if (sent == 0) {
                                ++profile->sent;
                                profile->sent_bytes += bytes;
                            }
                        }
                        if (sent != 0) {
                            perror("pc386 capture: write stream");
                            return 1;
                        }
                    }
                    if (single)
                        break;
                    continue;
                }
            }
        }
        nanosleep(&pause, NULL);
    }
    if (audio) {
        uint64_t audio_deadline = now_ns() + second / 10;
        int pending;
        while ((pending = service_audio(audio, initial_audio, &last_audio, &audio_sequence, limit, profile)) == 1 &&
               now_ns() < audio_deadline)
            nanosleep(&pause, NULL);
        if (pending != 0 || last_audio == 0) {
            fputs("pc386 capture: incomplete audio ring\n", stderr);
            return 1;
        }
    }
    fprintf(stderr, "pc386 capture: %u frames %s, %u copies discarded\n",
            frames, discard_video ? "validated" : "sent", discarded);
    return 0;
}

static unsigned number(const char *text, unsigned maximum)
{
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    return end != text && *end == '\0' && value > 0 && value <= maximum ? (unsigned)value : 0;
}

static void close_video(struct video_view *view)
{
    if (view->uncached)
        munmap(view->uncached, VIEW_BYTES);
    for (unsigned i = 0; i < SLOT_COUNT; ++i)
        if (view->trailer_maps[i])
            munmap(view->trailer_maps[i], view->page);
    if (view->cache_device >= 0)
        close(view->cache_device);
}

static int map_video(struct video_view *view, int fd, off_t offset, bool cached)
{
    if (!cached) {
        void *mapping = mmap(NULL, VIEW_BYTES, PROT_READ, MAP_SHARED, fd, offset);
        if (mapping == MAP_FAILED)
            return -1;
        view->uncached = mapping;
        for (unsigned i = 0; i < SLOT_COUNT; ++i) {
            view->slots[i] = (const uint32_t *)mapping + i * (SLOT_BYTES / 4);
            view->trailers[i] = view->slots[i] + TRAILER / 4;
        }
        return 0;
    }

    long page = sysconf(_SC_PAGESIZE);
    if (page < 64 || SLOT_BYTES % page || (page & (page - 1)) ||
        STRIDE * MAX_HEIGHT > SLOT_BYTES - page) {
        errno = EINVAL;
        return -1;
    }
    view->page = (size_t)page;
    view->cache_device = open("/dev/fes-window", O_RDONLY | O_CLOEXEC);
    if (view->cache_device < 0)
        return -1;
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        off_t trailer_page = offset + (i + 1) * SLOT_BYTES - page;
        void *mapping = mmap(NULL, page, PROT_READ, MAP_SHARED, fd, trailer_page);
        if (mapping == MAP_FAILED)
            return -1;
        view->trailer_maps[i] = mapping;
        view->trailers[i] = (const uint32_t *)mapping + (page - 64) / 4;
    }
    return 0;
}

int main(int argc, char **argv)
{
    bool single = false, with_audio = false;
    bool profiling = false, discard_video = false, cached = false, source_rate = false;
    unsigned seconds = 10, fps = 75;
    const char *path = "/dev/mem";
    off_t offset = window_base;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--single")) {
            single = true;
        } else if (!strcmp(argv[i], "--audio")) {
            with_audio = true;
        } else if (!strcmp(argv[i], "--profile")) {
            profiling = true;
        } else if (!strcmp(argv[i], "--discard-video")) {
            discard_video = true;
            profiling = true;
        } else if (!strcmp(argv[i], "--cached-video")) {
            cached = true;
        } else if (!strcmp(argv[i], "--source-rate")) {
            source_rate = true;
        } else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = number(argv[++i], 300);
        } else if (!strcmp(argv[i], "--fps") && i + 1 < argc) {
            fps = number(argv[++i], 75);
        } else if (!strcmp(argv[i], "--memory-file") && i + 1 < argc) {
            path = argv[++i];
            offset = 0;
        } else {
            seconds = 0;
            break;
        }
    }
    if (!seconds || !fps || (with_audio && (single || discard_video)) || (cached && offset == 0)) {
        fputs("Usage: pc386_native_capture_reader [--single | --seconds 1..300] [--fps 1..75 | --source-rate]\n"
              "       [--audio | --discard-video] [--profile] [--cached-video | --memory-file HOST_FIXTURE]\n", stderr);
        return 2;
    }

    int fd = open(path, O_RDONLY | O_SYNC | O_CLOEXEC);
    if (fd < 0) {
        perror(path);
        return 1;
    }
    struct stat status;
    off_t audio_offset = offset ? audio_base : AUDIO_FIXTURE_OFFSET;
    off_t fixture_size = with_audio ? audio_offset + AUDIO_VIEW_BYTES : VIEW_BYTES;
    if (offset == 0 && (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) ||
                        status.st_size != fixture_size)) {
        fputs("pc386 capture: capture-window fixture has the wrong size or type\n", stderr);
        close(fd);
        return 1;
    }
    struct video_view view = {.cache_device = -1};
    if (map_video(&view, fd, offset, cached) < 0) {
        perror(cached ? "pc386 capture: open /dev/fes-window and map trailers" : "pc386 capture: mmap video");
        close(fd);
        close_video(&view);
        return 1;
    }
    void *audio = NULL;
    if (with_audio)
        audio = mmap(NULL, AUDIO_VIEW_BYTES, PROT_READ, MAP_SHARED, fd, audio_offset);
    close(fd);
    if (audio == MAP_FAILED) {
        perror("pc386 capture: mmap audio");
        close_video(&view);
        return 1;
    }
    uint32_t *pixels = malloc(STRIDE * MAX_HEIGHT);
    int result = 1;
    int flags = discard_video ? 0 : fcntl(STDOUT_FILENO, F_GETFL);
    if (!pixels) {
        perror("pc386 capture: allocate frame");
    } else if (!discard_video && (flags < 0 || fcntl(STDOUT_FILENO, F_SETFL, flags | O_NONBLOCK) < 0)) {
        perror("pc386 capture: make output nonblocking");
    } else {
        init_crc();
        struct profile stats = {0};
        if (profiling)
            stats.start = now_ns();
        result = run(&view, audio, pixels, single, seconds, fps, source_rate,
                     discard_video, profiling ? &stats : NULL);
        if (!discard_video && fcntl(STDOUT_FILENO, F_SETFL, flags) < 0 && result == 0) {
            perror("pc386 capture: restore output flags");
            result = 1;
        }
        if (profiling)
            report_profile(&stats, discard_video, result);
    }
    free(pixels);
    if (audio)
        munmap(audio, AUDIO_VIEW_BYTES);
    close_video(&view);
    return result;
}
