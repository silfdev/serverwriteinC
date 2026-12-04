#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64

#include "storageEngine.h"
#include "common.h"

#include <stdlib.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>

static int64_t get_df_size(const int fd){
    struct stat st;
    if (fstat(fd, &st) < 0){
        perror("fstat");
        return -1;
    }
    return (int64_t) st.st_size;
}

int disk_close(DiskFile* df){
    if (df == NULL || df->file_descriptor < 0){
        perror("FD close");
        return -EINVAL;
    }

    pthread_mutex_lock(&df->lock);
    if (close(df->file_descriptor) < 0){
        perror("Close");
        pthread_mutex_unlock(&df->lock);
        return -errno;
    }
    df->file_descriptor = -1;
    df->file_size = 0;
    df->is_open = false;
    pthread_mutex_unlock(&df->lock);

    pthread_mutex_destroy(&df->lock);
    return 0;
}

int disk_read_page(DiskFile* df, void* buf, uint64_t page_id){
    if (df == NULL){
        perror("read df not found");
        return -EINVAL;
    }
    if (df->file_descriptor < 0 || !df->is_open){
        return -EBADF;
    }
    if (page_id > UINT64_MAX / PAGE_SIZE){
        perror("page id overflow");
        return -EOVERFLOW;
    }
    int status = 0;
    pthread_mutex_lock(&df->lock);

    off_t base_offset = (off_t) (page_id * PAGE_SIZE);
    uint8_t* cursor = (uint8_t*) buf;
    size_t total_read = 0;

    if (lseek(df->file_descriptor, base_offset, SEEK_SET) == (off_t) -1){
        status = -errno;
        goto cleanup;
    }

    while (total_read < PAGE_SIZE){
        ssize_t current_read = read(
                                    df->file_descriptor,
                                    cursor + total_read,
                                    PAGE_SIZE - total_read
                                    );
        if (current_read < 0){
            if (errno == EINTR) continue;
            status = -errno;
            goto cleanup;
        }
        if (current_read == 0){
            status = -ENOENT;
            goto cleanup;
        }
        total_read += current_read;
    }


cleanup:
    pthread_mutex_unlock(&df->lock);
    return status;

}
int disk_write_page(DiskFile* df, const void* buf, uint64_t page_id){
    if (df == NULL){
        perror("write df not found");
        return -EINVAL;
    }
    if (df->file_descriptor < 0 || !df->is_open){
        return -EBADF;
    }

    if (page_id > UINT64_MAX / PAGE_SIZE){
        perror("page id overflow");
        return -EOVERFLOW;
    }
    int status = 0;
    pthread_mutex_lock(&df->lock);

    off_t base_offset = (off_t) (page_id * PAGE_SIZE);
    uint8_t* cursor = (uint8_t*) buf;
    size_t total_write = 0;

    if (lseek(df->file_descriptor, base_offset, SEEK_SET) == (off_t) -1){
        status = -errno;
        goto cleanup;
    }
    while (total_write < PAGE_SIZE){
        ssize_t current_write = write(
                                    df->file_descriptor,
                                    cursor + total_write,
                                    PAGE_SIZE - total_write
                                    );
        if (current_write < 0){
            if (errno == EINTR) continue;
            status = -errno;
            goto cleanup;
        }
        if (current_write == 0){
            status = -EIO;
            goto cleanup;
        }
        total_write += current_write;
    }
    uint64_t end_pos = (uint64_t) base_offset + PAGE_SIZE;
    if (end_pos > df->file_size) df->file_size = end_pos;
cleanup:
    pthread_mutex_unlock(&df->lock);
    return status;
}

uint64_t disk_get_page_count(const DiskFile df){
    if (df.file_descriptor < 0) return 0;
    return df.file_size / PAGE_SIZE;
}

DiskFile disk_open(const char* pathname){
    DiskFile df;
    memset(&df, 0, sizeof(DiskFile));
    df.file_descriptor = -1;
    if (pathname == NULL){
        return df;
    }
    df.file_descriptor = open(pathname, O_CREAT | O_RDWR | O_BINARY, 0644);
    if (df.file_descriptor < 0){
        perror("open error");
        return df;
    }
    int rc = pthread_mutex_init(&df.lock, NULL);
    if (rc != 0){
        df.file_descriptor = -1;
        return df;
    }
    df.file_size = (uint64_t) get_df_size(df.file_descriptor);
    df.is_open = true;

    return df;
}




