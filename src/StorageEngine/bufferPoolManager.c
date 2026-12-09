#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

#include <assert.h>

#include "storageEngine.h"
#include "common.h"


static int attach_head(BufferPoolManager* cache, FrameDesc* node){
    if (!cache||
        !node||
        !cache->dummyHead||
        !cache->dummyTail ||
        !cache->dummyHead->next ||
        !cache->dummyTail->prev){
        return -EINVAL;
    }

    cache->dummyHead->next->prev = node;
    node->next = cache->dummyHead->next;
    node->prev = cache->dummyHead;
    cache->dummyHead->next = node;

    return 0;
}
static int detach_node(FrameDesc* node){
    if (!node) return -EINVAL;
    node->next->prev = node->prev;
    node->prev->next = node->next;
    node->prev = NULL;
    node->next = NULL;
    return 0;
}
static size_t hashKey(uint64_t key, size_t bucketCount){
    key ^= key >> 33;
    key *= 11400714819323198485ULL;
    key ^= key >> 29;
    return (size_t)(key % bucketCount);
}
static int hash_insert(BufferPoolManager* bpm, FrameDesc* node){
    if (!bpm || !node || !bpm->buckets || !bpm->bucketCount) return -EINVAL;

    size_t idx = hashKey(node->page_id, bpm->bucketCount);
    node->hashNext = bpm->buckets[idx];
    bpm->buckets[idx] = node;
    return 0;
}
static int hash_find(BufferPoolManager* bpm, uint64_t page_id, FrameDesc** node_result){
    if (!bpm || !node_result || !bpm->bucketCount || !bpm->buckets) return -EINVAL;
    size_t idx = hashKey(page_id, bpm->bucketCount);
    FrameDesc* curr_find = bpm->buckets[idx];
    while (curr_find != NULL){
        if (curr_find->page_id == page_id){
            *node_result = curr_find;
            return 0;
        }
        curr_find = curr_find->hashNext;
    }
    return -ENOENT;
}
static int hash_remove(BufferPoolManager* bpm, uint64_t page_id){
    if (!bpm || !bpm->bucketCount || !bpm->buckets) return -EINVAL;
    size_t idx = hashKey(page_id, bpm->bucketCount);
    FrameDesc* curr_find = bpm->buckets[idx];
    FrameDesc* prev_find = NULL;
    while (curr_find != NULL){
        if (curr_find->page_id == page_id){
            if (prev_find == NULL){
                bpm->buckets[idx] = curr_find->hashNext;
            }else{
                prev_find->hashNext = curr_find->hashNext;
            }
            curr_find->hashNext = NULL;
            return 0;
        }
        prev_find = curr_find;
        curr_find = curr_find->hashNext;

    }
    return -ENOENT;

}

int bp_init(BufferPoolManager* bpm_buf, DiskFile* df, size_t pool_size){
    if (!bpm_buf ||
        !df ||
        df->file_descriptor < 0 ||
        !pool_size){
            return -EINVAL;
        }
    if (pool_size > SIZE_MAX / PAGE_SIZE ||
        pool_size > (SIZE_MAX - 1) / 2) {
        return -EOVERFLOW;
    }
    memset(bpm_buf, 0, sizeof(BufferPoolManager));
    bpm_buf->file_fd = df;
    bpm_buf->poolSize = pool_size;
    bpm_buf->bucketCount = pool_size * 2 + 1; // create a 2n + 1 space of hashMap to reduce chance of hash collision
    int rc = pthread_mutex_init(&bpm_buf->poolLock, NULL);
    if (rc != 0) return -rc;
    bpm_buf->frames = (uint8_t*) malloc(sizeof(uint8_t) * pool_size * PAGE_SIZE);
    bpm_buf->frame_locks = (pthread_rwlock_t*) calloc(pool_size, sizeof(pthread_rwlock_t));
    bpm_buf->buckets = (FrameDesc**) calloc(bpm_buf->bucketCount, sizeof(FrameDesc*));
    bpm_buf->descriptors = (FrameDesc*) calloc(pool_size, sizeof(FrameDesc));
    bpm_buf->dummyHead = (FrameDesc*) malloc(sizeof(FrameDesc));
    bpm_buf->dummyTail = (FrameDesc*) malloc(sizeof(FrameDesc));
    size_t inited_rwlocks = 0;
    if (bpm_buf->frame_locks){
        for (size_t i = 0; i < pool_size; i++){
            rc = pthread_rwlock_init(&bpm_buf->frame_locks[i], NULL);
            if (rc != 0) break;
            inited_rwlocks++;
        }
    }

    if (!bpm_buf->buckets ||
        !bpm_buf->descriptors ||
        !bpm_buf->dummyHead ||
        !bpm_buf->dummyTail ||
        !bpm_buf->frames ||
        !bpm_buf->frame_locks ||
        rc != 0
        ){
        free(bpm_buf->dummyTail);
        free(bpm_buf->dummyHead);
        free(bpm_buf->descriptors);
        free(bpm_buf->buckets);
        free(bpm_buf->frames);
        pthread_mutex_destroy(&bpm_buf->poolLock);
        if (bpm_buf->frame_locks) {
            for (size_t i = 0; i < inited_rwlocks; i++) {
                pthread_rwlock_destroy(&bpm_buf->frame_locks[i]);
            }
            free(bpm_buf->frame_locks);
        }
        memset(bpm_buf, 0, sizeof(BufferPoolManager));
        if (rc != 0) return -rc;
        return -ENOMEM;
    }
    bpm_buf->dummyHead->prev = NULL;
    bpm_buf->dummyHead->next = bpm_buf->dummyTail;
    bpm_buf->dummyHead->hashNext = NULL;
    bpm_buf->dummyTail->prev = bpm_buf->dummyHead;
    bpm_buf->dummyTail->next = NULL;
    bpm_buf->dummyTail->hashNext = NULL;

    for (size_t i = 0; i < pool_size; i++) {
        bpm_buf->descriptors[i].page_id = INVALID_PAGE_ID;
        bpm_buf->descriptors[i].pin_count = 0;
        bpm_buf->descriptors[i].is_dirty = false;
        bpm_buf->descriptors[i].prev = NULL;
        bpm_buf->descriptors[i].hashNext = NULL;
        bpm_buf->descriptors[i].next = (i + 1 < pool_size) ? &bpm_buf->descriptors[i + 1] : NULL;
    }
    bpm_buf->free_list = &bpm_buf->descriptors[0];
    return 0;
}

int get_frame_id(BufferPoolManager* bpm_buf, FrameDesc* frame_descriptor, size_t* out_frame_id){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        !frame_descriptor ||
        !out_frame_id ||
        bpm_buf->descriptors > frame_descriptor
        ){
        return -EINVAL;
    }
    *out_frame_id = frame_descriptor - bpm_buf->descriptors;
    return 0;
}
int bp_pin_page_locked(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        frame_id >= bpm_buf->poolSize ||
        frame_id > OVERFLOW_ID / PAGE_SIZE ||
        bpm_buf->descriptors[frame_id].page_id == INVALID_PAGE_ID
        ){
            return -EINVAL;
        }
    int rc = 0;
    if (bpm_buf->descriptors[frame_id].pin_count == 0){
        rc = detach_node(&bpm_buf->descriptors[frame_id]);
        if (rc != 0) return rc;
    }
    bpm_buf->descriptors[frame_id].pin_count++;
    bpm_buf->descriptors[frame_id].is_dirty = (is_dirty ? true: bpm_buf->descriptors[frame_id].is_dirty);
    return rc;

}
int bp_unpin_page_locked(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        frame_id >= bpm_buf->poolSize ||
        frame_id > OVERFLOW_ID / PAGE_SIZE ||
        bpm_buf->descriptors[frame_id].pin_count == 0 ||
        bpm_buf->descriptors[frame_id].page_id == INVALID_PAGE_ID
        ){
            return -EINVAL;
        }
    int rc = 0;
    bpm_buf->descriptors[frame_id].pin_count--;
    bpm_buf->descriptors[frame_id].is_dirty = (is_dirty ? true: bpm_buf->descriptors[frame_id].is_dirty);

    if (bpm_buf->descriptors[frame_id].pin_count == 0){
        rc = attach_head(bpm_buf, &bpm_buf->descriptors[frame_id]);
        if (rc != 0) return rc;
    }
    return rc;

}
int bp_pin_page(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        frame_id >= bpm_buf->poolSize ||
        frame_id > OVERFLOW_ID / PAGE_SIZE
        ){
            return -EINVAL;
        }
    pthread_mutex_lock(&bpm_buf->poolLock);
    int rc = bp_pin_page_locked(bpm_buf, frame_id, is_dirty);
    pthread_mutex_unlock(&bpm_buf->poolLock);

    return rc;
}
int bp_unpin_page(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        frame_id >= bpm_buf->poolSize ||
        frame_id > OVERFLOW_ID / PAGE_SIZE
        ){
            return -EINVAL;
        }
    pthread_mutex_lock(&bpm_buf->poolLock);
    int rc = bp_unpin_page_locked(bpm_buf, frame_id, is_dirty);
    pthread_mutex_unlock(&bpm_buf->poolLock);

    return rc;
}
int bp_flush_page(BufferPoolManager* bpm_buf, size_t frame_id){
    if (!bpm_buf ||
        !bpm_buf->descriptors ||
        !bpm_buf->frames ||
        !bpm_buf->frame_locks ||
        !bpm_buf->file_fd ||
        frame_id >= bpm_buf->poolSize ||
        frame_id > OVERFLOW_ID / PAGE_SIZE
        ){
            return -EINVAL;
        }
    pthread_mutex_lock(&bpm_buf->poolLock);
    if (!bpm_buf->descriptors[frame_id].is_dirty || bpm_buf->descriptors[frame_id].page_id == INVALID_PAGE_ID){
        pthread_mutex_unlock(&bpm_buf->poolLock);
        return 0;
    }
    int rc = bp_pin_page_locked(bpm_buf, frame_id, false);
    if (rc != 0){
        pthread_mutex_unlock(&bpm_buf->poolLock);
        return rc;
    }
    uint64_t target_page_id = bpm_buf->descriptors[frame_id].page_id;
    pthread_mutex_unlock(&bpm_buf->poolLock);
    pthread_rwlock_rdlock(&bpm_buf->frame_locks[frame_id]);
    rc = disk_write_page(bpm_buf->file_fd, &bpm_buf->frames[frame_id * PAGE_SIZE], target_page_id);
    if (rc != 0){
        pthread_rwlock_unlock(&bpm_buf->frame_locks[frame_id]);
        bp_unpin_page(bpm_buf, frame_id, false);
        return rc;
    }
    pthread_rwlock_unlock(&bpm_buf->frame_locks[frame_id]);
    pthread_mutex_lock(&bpm_buf->poolLock);
    bpm_buf->descriptors[frame_id].is_dirty = false;
    rc = bp_unpin_page_locked(bpm_buf, frame_id, false);
    if (rc != 0){
        pthread_mutex_unlock(&bpm_buf->poolLock);
        return rc;
    }
    pthread_mutex_unlock(&bpm_buf->poolLock);
    return 0;
}
