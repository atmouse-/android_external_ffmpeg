/*
 * V4L2 mem2mem helper functions
 *
 * Copyright (C) 2017 Alexis Ballier <aballier@gentoo.org>
 * Copyright (C) 2017 Jorge Ramirez <jorge.ramirez-ortiz@linaro.org>
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AVCODEC_V4L2_M2M_H
#define AVCODEC_V4L2_M2M_H

#include <semaphore.h>
#include <unistd.h>
#include <dirent.h>
#include <linux/videodev2.h>
#include <pthread.h>

#include "libavcodec/avcodec.h"
#include "libavutil/fifo.h"
#include "v4l2_context.h"
#include "mvx-v4l2-controls.h"

#define MAX_CAPTURE_SPACE (512 * 1024 * 1024)
#define MAX_B_FRAMES  7
#define PTS_BUFFER_LEN  32

#define V4L2_MEM_IS_DMABUF(v4l2buf) (v4l2buf->buf.memory == V4L2_MEMORY_DMABUF)
#define V4L2_MEM_IS_MMAP(v4l2buf) (v4l2buf->buf.memory == V4L2_MEMORY_MMAP)

#define container_of(ptr, type, member) ({ \
        const __typeof__(((type *)0)->member ) *__mptr = (ptr); \
        (type *)((char *)__mptr - offsetof(type,member) );})

#define V4L_M2M_DEFAULT_OPTS \
    { "num_output_buffers", "Number of buffers in the output context",\
        OFFSET(num_output_buffers), AV_OPT_TYPE_INT, { .i64 = 8 }, 2, INT_MAX, FLAGS }

#define V4L_M2M_ENCODE_RC_MODE(name, desc) \
    { #name, desc, 0, AV_OPT_TYPE_CONST, { .i64 = V4L2_MPEG_VIDEO_BITRATE_MODE_ ## name }, \
      0, 0, FLAGS, "rc_mode" }
#define V4L_M2M_ENCODE_RC_OPTIONS \
    { "rc_enable", "rate control enable",\
        OFFSET(rc_enable), AV_OPT_TYPE_INT, { .i64 = 1 }, 0, 1, FLAGS }, \
    { "qp", "Constant QP (for I-P-B frames)", \
        OFFSET(qp), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 51, FLAGS }, \
    { "qpi", "Constant QP (for I frames)", \
        OFFSET(qpi), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 51, FLAGS }, \
    { "qpp", "Constant QP (for P frames)", \
        OFFSET(qpp), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 51, FLAGS }, \
    { "qpb", "Constant QP (for B frames)", \
        OFFSET(qpb), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 51, FLAGS }, \
    { "rc_mode", "Set rate control mode", \
        OFFSET(rc_mode), AV_OPT_TYPE_INT, \
        { .i64 = V4L2_MPEG_VIDEO_BITRATE_MODE_VBR }, V4L2_MPEG_VIDEO_BITRATE_MODE_VBR, V4L2_MPEG_VIDEO_BITRATE_MODE_CBR, FLAGS, "rc_mode" }, \
    V4L_M2M_ENCODE_RC_MODE(VBR,  "Variable-bitrate"), \
    V4L_M2M_ENCODE_RC_MODE(CBR,  "Constant-bitrate")

#define V4L_M2M_PROFILE(name, value)  \
    {name, name, 0, AV_OPT_TYPE_CONST, { .i64 = value }, 0, 0, FLAGS, "profile" }

#define V4L_M2M_LEVEL(name, value) \
    {name, name, 0, AV_OPT_TYPE_CONST, { .i64 = value }, 0, 0, FLAGS, "level" }

#define V4L_M2M_ENCODE_GOP_TYPE(name, value) \
    { name, name, 0, AV_OPT_TYPE_CONST, { .i64 = value }, 0, 0, FLAGS, "gop_type" }
#define V4L_M2M_ENCODE_GOP_OPTIONS \
    {"bf", "set maximum number of B-frames between non-B-frames", OFFSET(max_b_frames), AV_OPT_TYPE_INT, {.i64 = 3 }, -1, MAX_B_FRAMES, FLAGS, "bf"}, \
    { "gop_type", "gop type: bidirectional,low delay,pyramid...",\
        OFFSET(gop_type), AV_OPT_TYPE_INT, { .i64 = MVX_GOP_TYPE_NONE }, MVX_GOP_TYPE_NONE, MVX_GOP_TYPE_GDR, FLAGS, "gop_type" }, \
    V4L_M2M_ENCODE_GOP_TYPE("none",  MVX_GOP_TYPE_NONE), \
    V4L_M2M_ENCODE_GOP_TYPE("bidirectional",  MVX_GOP_TYPE_BIDIRECTIONAL), \
    V4L_M2M_ENCODE_GOP_TYPE("lowdelay",  MVX_GOP_TYPE_LOW_DELAY), \
    V4L_M2M_ENCODE_GOP_TYPE("pyramid",  MVX_GOP_TYPE_PYRAMID), \
    V4L_M2M_ENCODE_GOP_TYPE("svct3",  MVX_GOP_TYPE_SVCT3)

enum mvx_gop_type {
    MVX_GOP_TYPE_NONE,
    MVX_GOP_TYPE_BIDIRECTIONAL,
    MVX_GOP_TYPE_LOW_DELAY,
    MVX_GOP_TYPE_PYRAMID,
    MVX_GOP_TYPE_SVCT3,
    MVX_GOP_TYPE_GDR
};

typedef struct V4L2m2mContext {
    char devname[PATH_MAX];
    int fd;

    /* the codec context queues */
    V4L2Context capture;
    V4L2Context output;

    /* dynamic stream reconfig */
    AVCodecContext *avctx;
    sem_t refsync;
    atomic_uint refcount;
    int reinit;

    /* null frame/packet received */
    int draining;
    int flushing;
    AVPacket buf_pkt;

    /* Reference to a frame. Only used during encoding */
    AVFrame *frame;

    /* Reference to self; only valid while codec is active. */
    struct V4L2m2mContext *self_ref;

    /* reference back to V4L2m2mPriv */
    void *priv;

    pthread_mutex_t lock;
    AVFifo *pts_fifo;
    int64_t bframe_delay_time;
    int first_frame_after_flush;
} V4L2m2mContext;

typedef struct V4L2m2mPriv {
    AVClass *class;

    V4L2m2mContext *context;   ///< RefStruct reference

    int num_output_buffers;
    int num_capture_buffers;

    int rc_enable;
    int qp;
    int qpi;
    int qpp;
    int qpb;
    int rc_mode;

    int profile;
    int level;

    int gop_type;
    int max_b_frames;
    int dsl_frame_width;
    int dsl_frame_height;
    int qmin;
    int qmax;
    int gop_size;
} V4L2m2mPriv;

/**
 * Allocate a new context and references for a V4L2 M2M instance.
 *
 * @param[in] ctx The V4L2m2mPriv instantiated by the encoder/decoder.
 * @param[out] ctx The V4L2m2mContext.
 *
 * @returns 0 in success, a negative error code otherwise.
 */
int ff_v4l2_m2m_create_context(V4L2m2mPriv *priv, V4L2m2mContext **s);


/**
 * Probes the video nodes looking for the required codec capabilities.
 *
 * @param[in] ctx The V4L2m2mPriv instantiated by the encoder/decoder.
 *
 * @returns 0 if a driver is found, a negative number otherwise.
 */
int ff_v4l2_m2m_codec_init(V4L2m2mPriv *priv);

/**
 * Releases all the codec resources if all AVBufferRefs have been returned to the
 * ctx. Otherwise keep the driver open.
 *
 * @param[in] The V4L2m2mPriv instantiated by the encoder/decoder.
 *
 * @returns 0
 *
 */
int ff_v4l2_m2m_codec_end(V4L2m2mPriv *priv);

/**
 * Reinitializes the V4L2m2mContext when the driver cannot continue processing
 * with the capture parameters.
 *
 * @param[in] ctx The V4L2m2mContext instantiated by the encoder/decoder.
 *
 * @returns 0 in case of success, negative number otherwise
 */
int ff_v4l2_m2m_codec_reinit(V4L2m2mContext *ctx);

/**
 * Reinitializes the V4L2m2mContext when the driver cannot continue processing
 * with the  any of the current V4L2Contexts (ie, changes in output and capture).
 *
 * @param[in] ctx The V4L2m2mContext instantiated by the encoder/decoder.
 *
 * @returns 0 in case of success, negative number otherwise
 */
int ff_v4l2_m2m_codec_full_reinit(V4L2m2mContext *ctx);

#endif /* AVCODEC_V4L2_M2M_H */
