#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include "storageEngine.h"
#include "common.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>

static int64_t get_file_size(int fd){
    struct stat st;
    if (fstat(fd, &st) < 0){
        perror("fstat");
        return -1;
    }
    return (int64_t) st.st_size;
}

int disk_close(DiskFile file){
    return close(file.file_descriptor);
}

uint64_t disk_get_page_count(DiskFile file){
    return file.file_size / PAGE_SIZE;
}

DiskFile disk_open(const char* pathname){
    DiskFile df;
    df.file_descriptor = open(pathname, O_CREAT | O_RDWR, 0644);
    if (df.file_descriptor < 0){
        perror("open error");
        return df;
    }
    df.file_size = (uint64_t) get_file_size(df.file_descriptor);
    return df;
}



int main(){
    DiskFile file;
    file = disk_open("../bin/data.bin");
    if (file.file_descriptor < 0) return -1;
    int page_count = disk_get_page_count(file);
    printf("%d", page_count);
    disk_close(file);
    return 1;
}
