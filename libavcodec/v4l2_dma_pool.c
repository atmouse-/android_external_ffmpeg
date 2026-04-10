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
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <linux/videodev2.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include "libavutil/mem.h"
#include "v4l2_dma_pool.h"

static inline V4L2m2mContext *ctx_to_m2mctx(V4L2Context *ctx)
{
    return V4L2_TYPE_IS_OUTPUT(ctx->type) ?
        container_of(ctx, V4L2m2mContext, output) :
        container_of(ctx, V4L2m2mContext, capture);
}

static void dmabuf_insert_list(V4L2Dmabuf* buf, V4L2DmabufPool* pool)
{
    if (!pool->buffer_list) {
        pool->buffer_list = buf;
    } else {
        buf->next = pool->buffer_list;
        pool->buffer_list = buf;
    }
}

static void dmabuf_remove_list(V4L2Dmabuf* buf, V4L2DmabufPool* pool)
{
    V4L2Dmabuf* current;

    if (pool->buffer_list == NULL) {
        return;
    }

    if (pool->buffer_list == buf) {
        pool->buffer_list = buf->next;
        return;
    }

    current = pool->buffer_list;
    while (current->next != NULL && current->next!= buf)
        current = current->next;

    if (current) {
        current->next = buf->next;
    }
    return;
}

static V4L2Dmabuf* find_free_dmabuf(V4L2DmabufPool* pool)
{
    V4L2Dmabuf* current;
    current = pool->buffer_list;
    while (current!= NULL) {
        if (current->state == V4L2_DMABUF_FREE)
            return current;
        current = current->next;
    }

    return NULL;
}

V4L2DmabufPool* ff_v4l2_allocate_dmapool(V4L2Context *v4l2ctx, int v4l2buf_num, enum V4L2Dmapool_mode mode)
{
    V4L2DmabufPool* pool = av_mallocz(sizeof(V4L2DmabufPool));
    V4L2m2mContext *s = ctx_to_m2mctx(v4l2ctx);

    if (mode == V4L2_DMAPOOL_FIX_MAP) {
        pool->min_buffer_num = v4l2buf_num;
        pool->max_buffer_num = pool->min_buffer_num;
    } else {
        pool->min_buffer_num = v4l2buf_num + V4L2_EXTRA_DMABUFS;
        pool->max_buffer_num = V4L2_MAX_ALLCATE_BUFS;
    }
    pool->v4l2ctx = v4l2ctx;
    pool->mode = mode;

    pool->dmadev_fd = open("/dev/dma_heap/system", O_RDWR);
    if (pool->dmadev_fd < 0) {
        av_log(s->avctx, AV_LOG_ERROR, "can't initialize mutex\n");
        return NULL;
    };

    return pool;
}

V4L2Dmabuf* ff_v4l2_allocate_dmabuf(V4L2DmabufPool* pool, V4L2Buffer* v4l2buf)
{
    V4L2m2mContext *s = ctx_to_m2mctx(pool->v4l2ctx);
    int v4l2buf_index = v4l2buf->buf.index;
    struct dma_heap_allocation_data alloc_data = {
        .fd_flags = O_RDWR | O_CLOEXEC,
    };
    V4L2Dmabuf* buf = NULL;
    int offset = 0;
    void* mm_addr = NULL;
    int i;

    /*step1: allocate from free list*/
    if (pool->mode == V4L2_DMAPOOL_FIX_MAP) {
        buf = v4l2buf->dmabuf;
        if (buf) {
            if (buf->state == V4L2_DMABUF_FREE) {
                pool->free_buffer_num--;
                goto exit;
            } else {
                buf = NULL;
                goto exit;
            }
        }
    } else if (pool->mode == V4L2_DMAPOOL_AUTO_GROW) {
        if (pool->free_buffer_num) {
            buf = find_free_dmabuf(pool);
            if(buf) {
                pool->free_buffer_num--;
                goto exit;
            } else {
                av_log(s->avctx, AV_LOG_ERROR, "free buffer num > 0,but no dmabuf found.bug!\n");
                goto exit;
            }
        }
    }

    /*step2: allocate new buf from dmaheap*/
    if (pool->allocate_buffer_num >= pool->max_buffer_num) {
        av_log(s->avctx, AV_LOG_WARNING, "dmabuf has reached up limitation\n");
        goto exit;
    }

    buf = av_mallocz(sizeof(V4L2Dmabuf));
    alloc_data.len = v4l2buf->total_length;
    alloc_data.fd = 0;
    if (ioctl(pool->dmadev_fd, DMA_HEAP_IOCTL_ALLOC, &alloc_data) < 0) {
        av_log(s->avctx, AV_LOG_WARNING, "dma heap is full!!!\n");
        av_free(buf);
        buf = NULL;
        goto exit;
    }
    mm_addr = mmap(NULL, alloc_data.len, PROT_READ | PROT_WRITE,
                MAP_SHARED, alloc_data.fd, 0);

    for (i = 0; i < v4l2buf->num_planes; i++) {
        buf->fd[i] = alloc_data.fd;
        buf->mm_addr[i] = mm_addr;
        buf->offset[i] = offset;
        buf->len[i] = v4l2buf->plane_info[i].length;
        offset += buf->len[i];
    }

    buf->index = (pool->mode == V4L2_DMAPOOL_FIX_MAP) ? v4l2buf_index : pool->allocate_id++;
    buf->planes = v4l2buf->num_planes;
    buf->pool = pool;
    buf->state = V4L2_DMABUF_FREE;
    dmabuf_insert_list(buf, pool);
    pool->allocate_buffer_num++;
    pool->allocate_buffer_bytes += alloc_data.len;
exit:
    return buf;
}

void ff_v4l2_cleanup_dmabuf(V4L2Dmabuf* buf)
{
    for (int i = 0; i < buf->planes; i++) {
        munmap(buf->mm_addr[i], buf->len[i]);
        close(buf->fd[i]);
    }
    av_free(buf);
}

void ff_v4l2_free_dmabuf(V4L2Dmabuf* buf, int cached)
{
    V4L2DmabufPool* pool = buf->pool;

    if (cached) {
        int cond1 = pool->free_buffer_num <= V4L2_FREE_BUF_TARGET_NUM;
        int cond2 = pool->allocate_buffer_num <= pool->min_buffer_num;
        int cond3 = pool->allocate_buffer_bytes <= V4L2_MIN_ALLOCATE_BYTES;

        if (cond1 && (cond2 || cond3)) {
                buf->state = V4L2_DMABUF_FREE;
                pool->free_buffer_num++;
                return;
        }
    }
    for (int i = 0; i < buf->planes; i++)
        pool->allocate_buffer_bytes -= buf->len[i];
    pool->allocate_buffer_num--;
    dmabuf_remove_list(buf, pool);
    ff_v4l2_cleanup_dmabuf(buf);
    return;
}

void ff_v4l2buf_attach_dmabuf(V4L2Buffer* v4l2buf, V4L2Dmabuf* buf)
{
    for (int i = 0; i < v4l2buf->num_planes; i++) {
        v4l2buf->plane_info[i].dmafd = buf->fd[i];
        v4l2buf->plane_info[i].mm_addr = buf->mm_addr[i];
        v4l2buf->plane_info[i].offset = buf->offset[i];
    }
    v4l2buf->dmabuf = buf;
    buf->state = V4L2_DMABUF_ATTACHED;
    return;
}

/**
 *  called after v4l2buf -> avpkt or avframe
 */
void ff_v4l2buf_detach_dmabuf(V4L2Buffer* v4l2buf)
{
    V4L2Dmabuf* buf = v4l2buf->dmabuf;
    buf->state = V4L2_DMABUF_DETACHED;
    if (buf->pool->mode == V4L2_DMAPOOL_AUTO_GROW) {
        v4l2buf->dmabuf = NULL;
        for (int i = 0; i < v4l2buf->num_planes; i++) {
            v4l2buf->plane_info[i].dmafd = 0;
            v4l2buf->plane_info[i].mm_addr = NULL;
        }
    }
    return;
}

void ff_v4l2_dmabuf_sync_to_device(V4L2Buffer* v4l2buf)
{
    struct dma_buf_sync sync;
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE;

    ioctl(v4l2buf->plane_info[0].dmafd, DMA_BUF_IOCTL_SYNC, &sync);
}

void ff_v4l2_dmabuf_sync_to_cpu(V4L2Buffer* v4l2buf)
{
    struct dma_buf_sync sync;
    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW;

    ioctl(v4l2buf->plane_info[0].dmafd, DMA_BUF_IOCTL_SYNC, &sync);
}

static int dmapool_flush(V4L2DmabufPool* pool)
{
    V4L2Dmabuf* current;

    current = pool->buffer_list;
    while (current!= NULL) {
        V4L2Dmabuf* buf = current;
        current = current->next;
        if (buf->state == V4L2_DMABUF_DETACHED)
            buf->state = V4L2_DMABUF_FLUSH;
        else
            ff_v4l2_cleanup_dmabuf(buf);

    }

    return 0;
}

void ff_v4l2_destory_dmapool(V4L2DmabufPool* pool)
{
    dmapool_flush(pool);
    close(pool->dmadev_fd);
    av_free(pool);
}
