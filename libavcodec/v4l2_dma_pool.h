/*
 * V4L2 dma pool functions.
 *
 * Copyright 2025 Cix Technology Group Co., Ltd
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
#ifndef V4L2_DMA_POOL_H
#define V4L2_DMA_POOL_H

#include "v4l2_m2m.h"
#include <libavutil/tree.h>

#define V4L2_MAX_ALLCATE_BUFS  64
#define V4L2_FREE_BUF_TARGET_NUM  (V4L2_MAX_ALLCATE_BUFS - 16)
#define V4L2_MIN_ALLOCATE_BYTES (15 * 1024 * 1024)
#define V4L2_EXTRA_DMABUFS 6
#define V4L2_MAX_DMABUF_SPACE (1024 * 1024 * 1024)

enum V4L2Dmapool_mode {
    V4L2_DMAPOOL_FIX_MAP = 0, /* fix map v4l2buf <-> dmabuf, better for framebuffer and less VPU MMU remap*/
    V4L2_DMAPOOL_AUTO_GROW /* up or down stream node easy to traffic*/
};

typedef struct V4L2DmabufPool {
    enum V4L2Dmapool_mode mode;
    int min_buffer_num;
    int max_buffer_num;
    int allocate_buffer_num;
    int allocate_buffer_bytes;
    int free_buffer_num;
    int dmadev_fd;
    V4L2Context *v4l2ctx;
    struct V4L2Dmabuf *buffer_list;
    /*just for debug*/
    int allocate_id;
} V4L2DmabufPool;

enum V4L2Dmabuf_state {
    V4L2_DMABUF_FREE = 0,
    V4L2_DMABUF_ATTACHED,
    V4L2_DMABUF_DETACHED,
    V4L2_DMABUF_FLUSH
};

typedef struct V4L2Dmabuf {
    int index;
    atomic_uint refcount;
    int planes;
    int fd[VIDEO_MAX_PLANES];
    int len[VIDEO_MAX_PLANES];
    int offset[VIDEO_MAX_PLANES];
    void *mm_addr[VIDEO_MAX_PLANES];
    enum V4L2Dmabuf_state state;
    V4L2DmabufPool *pool;
    struct V4L2Dmabuf* next;
} V4L2Dmabuf;

/**
 * allocate dma pool
 *
 * @param[in] ctx refs for one v4l2 context,output or capture
 * @param[in] v4l2buf_num the number of v4l2 buffer allocated
 * @param[in] mode map mode of this pool
 *
 * @returns poitnter of pool, in case of success,
 * AVERROR(ENOMEM) if the pool can't be created.
 */
V4L2DmabufPool* ff_v4l2_allocate_dmapool(V4L2Context *ctx, int v4l2buf_num, enum V4L2Dmapool_mode mode);

/**
 * allocate dmabuf from one pool
 *
 * @param[in] pool dma pool pointer
 * @param[in] v4l2buf related one v4l2 buffer
 *
 * @returns poitnter of dmabuf, in case of success,
 * AVERROR(ENOMEM) if the pool can't be created.
 */
V4L2Dmabuf* ff_v4l2_allocate_dmabuf(V4L2DmabufPool* pool, V4L2Buffer* v4l2buf);

/**
 * attach v4l2buf to one dmabuf
 *
 * @param[in] v4l2buf related one v4l2 buffer
 * @param[in] buf related one dmabuf
 *
 */
void ff_v4l2buf_attach_dmabuf(V4L2Buffer* v4l2buf, V4L2Dmabuf* buf);

/**
 * detach v4l2buf from its attached dmabuf
 *
 * @param[in] v4l2buf related one v4l2 buffer
 *
 */
void ff_v4l2buf_detach_dmabuf(V4L2Buffer* v4l2buf);

/**
 * detach v4l2buf from its attached dmabuf
 *
 * @param[in] v4l2buf related one v4l2 buffer
 *
 */
void ff_v4l2_free_dmabuf(V4L2Dmabuf* buf, int cached);

/**
 * clean up one dmabuf,unmap va and close dma fd
 *
 * @param[in] buf related one dmabuf
 *
 */
void ff_v4l2_cleanup_dmabuf(V4L2Dmabuf* buf);

/**
 * destroy one dma pool
 *
 * @param[in] pool dma pool pointer
 *
 */
void ff_v4l2_destory_dmapool(V4L2DmabufPool* pool);

/**
 * sync dmabuf to device from cpu to device
 *
 * @param[in] buf related one dmabuf
 *
 */
void ff_v4l2_dmabuf_sync_to_device(V4L2Buffer* v4l2buf);

/**
 * sync dmabuf from device to cpu
 *
 * @param[in] buf related one dmabuf
 *
 */
void ff_v4l2_dmabuf_sync_to_cpu(V4L2Buffer* v4l2buf);
#endif
