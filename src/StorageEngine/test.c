#include <stdio.h>
#include "storageEngine.h"
#include "common.h"
#include <string.h>

int main(){
    DiskFile file;
    disk_close(&file);
    uint8_t page_buf[4096];
    int result = page_init(page_buf);
    printf("%d", result);

    return 1;
}
