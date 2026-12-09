#include <stdint.h>
#include <pthread.h>
#include <stdbool.h>

#ifndef STORAGEENGINE_H
#define STORAGEENGINE_H

typedef struct {
    int file_descriptor;
    bool is_open;
    pthread_mutex_t lock;
    uint64_t file_size;
} DiskFile;

typedef struct __attribute__((packed)){
    uint16_t free_space5;
    uint16_t slot_count;
    uint32_t reserved;
} PageHeader;

typedef struct __attribute__((packed)){
    uint16_t offset;
    uint16_t length;
    uint8_t is_deleted;
    uint8_t padding[3];
} SlotEntry;

typedef struct FrameDesc FrameDesc;

struct FrameDesc {
    uint64_t page_id;
    uint64_t pin_count;
    bool is_dirty;
    FrameDesc* next;
    FrameDesc* prev;
    FrameDesc* hashNext;
};
typedef struct {
    DiskFile* file_fd;
    pthread_rwlock_t* frame_locks;
    pthread_mutex_t poolLock;
    FrameDesc* dummyHead; // pointer to dummy head
    FrameDesc* dummyTail; // pointer to dummy tail
    FrameDesc* descriptors; // DDL Node
    FrameDesc* free_list; // FrameDesc free_list[poolSize]
    FrameDesc** buckets; // hashMap buckets[bucketCount]
    size_t bucketCount;
    size_t poolSize;
    uint8_t* frames; // Frame contains page data - frames[PAGE_SIZE * poolSize]

} BufferPoolManager;

// Disk Manager
DiskFile disk_open(const char* pathname);

int disk_close(DiskFile* file);
int disk_read_page(DiskFile* df, void* buf, uint64_t page_id);
int disk_write_page(DiskFile* df, const void* buf, uint64_t page_id);
uint64_t disk_get_page_count(const DiskFile file);

// Storage Engine
int page_init(uint8_t* page_buf);
int page_free(uint8_t* page_buf);
int page_write_record(uint8_t* page_buf, uint8_t* wr_buf, uint16_t wr_length, uint16_t* out_slot_id);
int page_get_record(uint8_t* page_buf, uint16_t slot_id, uint8_t* record_buf, uint16_t record_buf_cap, uint16_t* out_length);
int page_delete_record(uint8_t* page_buf, uint16_t slot_id);
int page_compact(uint8_t* page_buf);


// Buffer Pool Manager
int bp_init(BufferPoolManager* bpm_buf, DiskFile* df, size_t pool_size);
int get_frame_id(BufferPoolManager* bpm_buf, FrameDesc* frame_descriptor, size_t* out_frame_id);
int bp_pin_page_locked(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty);
int bp_unpin_page_locked(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty);
int bp_pin_page(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty);
int bp_unpin_page(BufferPoolManager* bpm_buf, size_t frame_id, bool is_dirty);
int bp_flush_page(BufferPoolManager* bpm_buf, size_t frame_id);

#endif // STORAGEENGINE_H
