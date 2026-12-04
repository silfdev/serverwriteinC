#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "storageEngine.h"
#include "common.h"

/* ============================================================================
 * Minimalist C Test Harness
 * ============================================================================ */

static int g_total_tests = 0;
static int g_passed_tests = 0;
static int g_failed_tests = 0;
static int g_current_test_failed = 0;

#define TEST_ASSERT(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "    [FAIL] %s:%d: %s (Condition failed: %s)\n", \
                __FILE__, __LINE__, (msg), #cond); \
        g_current_test_failed = 1; \
        return; \
    } \
} while (0)

#define TEST_ASSERT_EQ_INT(expected, actual, msg) do { \
    long long _exp = (long long)(expected); \
    long long _act = (long long)(actual); \
    if (_exp != _act) { \
        fprintf(stderr, "    [FAIL] %s:%d: %s (Expected %lld, got %lld)\n", \
                __FILE__, __LINE__, (msg), _exp, _act); \
        g_current_test_failed = 1; \
        return; \
    } \
} while (0)

#define TEST_ASSERT_EQ_UINT(expected, actual, msg) do { \
    unsigned long long _exp = (unsigned long long)(expected); \
    unsigned long long _act = (unsigned long long)(actual); \
    if (_exp != _act) { \
        fprintf(stderr, "    [FAIL] %s:%d: %s (Expected %llu, got %llu)\n", \
                __FILE__, __LINE__, (msg), _exp, _act); \
        g_current_test_failed = 1; \
        return; \
    } \
} while (0)

#define RUN_TEST(fn) do { \
    g_total_tests++; \
    g_current_test_failed = 0; \
    fn(); \
    if (g_current_test_failed) { \
        g_failed_tests++; \
        fprintf(stderr, "  [X] %s\n", #fn); \
    } else { \
        g_passed_tests++; \
    } \
} while (0)

/* ============================================================================
 * Helper Utilities
 * ============================================================================ */

static void make_temp_db_path(char *buf, size_t cap, const char *tag) {
    static unsigned int counter = 0;
    counter++;
#ifdef _WIN32
    snprintf(buf, cap, "test_se_%s_%u.db", tag, counter);
#else
    snprintf(buf, cap, "/tmp/test_se_%s_%d_%u.db", tag, (int)getpid(), counter);
#endif
}

static void cleanup_temp_file(const char *path) {
    if (path != NULL) {
        remove(path);
    }
}

static void fill_deterministic_payload(uint8_t *buf, size_t len, uint32_t seed) {
    uint32_t state = seed ^ 0x9E3779B9U;
    for (size_t i = 0; i < len; i++) {
        state = state * 1664525U + 1013904223U;
        buf[i] = (uint8_t)((state >> 24) ^ (i & 0xFF));
    }
}

/* ============================================================================
 * GROUP A: DiskManager Tests (001 - 030)
 * ============================================================================ */

static void test_001_disk_open_null_path_returns_invalid(void) {
    DiskFile df = disk_open(NULL);
    TEST_ASSERT_EQ_INT(-1, df.file_descriptor, "NULL path should set fd = -1");
    TEST_ASSERT(!df.is_open, "NULL path should set is_open = false");
    TEST_ASSERT_EQ_UINT(0, df.file_size, "NULL path should set file_size = 0");
}

static void test_002_disk_open_empty_path_returns_invalid(void) {
    DiskFile df = disk_open("");
    TEST_ASSERT_EQ_INT(-1, df.file_descriptor, "Empty path should set fd = -1");
    TEST_ASSERT(!df.is_open, "Empty path should set is_open = false");
}

static void test_003_disk_open_creates_new_empty_file(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "003");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    TEST_ASSERT(df.is_open, "New file should open successfully");
    TEST_ASSERT(df.file_descriptor >= 0, "Valid fd expected");
    TEST_ASSERT_EQ_UINT(0, df.file_size, "New file size should be 0");
    TEST_ASSERT_EQ_UINT(0, disk_get_page_count(df), "New file page count should be 0");

    TEST_ASSERT_EQ_INT(0, disk_close(&df), "Close should succeed");
    cleanup_temp_file(path);
}

static void test_004_disk_open_existing_file_preserves_size(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "004");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t page[PAGE_SIZE];
    memset(page, 0xAB, PAGE_SIZE);
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 0), "Write page 0");
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 1), "Write page 1");
    TEST_ASSERT_EQ_INT(0, disk_close(&df), "Close first handle");

    DiskFile df2 = disk_open(path);
    TEST_ASSERT(df2.is_open, "Re-opened file should be open");
    TEST_ASSERT_EQ_UINT(2 * PAGE_SIZE, df2.file_size, "File size must persist across re-open");
    TEST_ASSERT_EQ_UINT(2, disk_get_page_count(df2), "Page count must be 2");

    TEST_ASSERT_EQ_INT(0, disk_close(&df2), "Close second handle");
    cleanup_temp_file(path);
}

static void test_005_disk_open_nonexistent_directory_fails(void) {
    DiskFile df = disk_open("/nonexistent_dir_xyz_99999/test.db");
    TEST_ASSERT_EQ_INT(-1, df.file_descriptor, "Nonexistent directory should fail");
    TEST_ASSERT(!df.is_open, "is_open should be false on failure");
}

static void test_006_disk_close_null_pointer_returns_einval(void) {
    TEST_ASSERT_EQ_INT(-EINVAL, disk_close(NULL), "disk_close(NULL) should return -EINVAL");
}

static void test_007_disk_close_unopened_struct_returns_einval(void) {
    DiskFile df;
    memset(&df, 0, sizeof(df));
    df.file_descriptor = -1;
    df.is_open = false;
    TEST_ASSERT_EQ_INT(-EINVAL, disk_close(&df), "Closing unopened struct should return -EINVAL");
}

static void test_008_disk_close_double_close_returns_einval(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "008");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    TEST_ASSERT(df.is_open, "Open succeeds");
    TEST_ASSERT_EQ_INT(0, disk_close(&df), "First close succeeds");
    TEST_ASSERT(!df.is_open, "is_open becomes false");
    TEST_ASSERT_EQ_INT(-1, df.file_descriptor, "fd becomes -1");
    TEST_ASSERT_EQ_INT(-EINVAL, disk_close(&df), "Second close returns -EINVAL");

    cleanup_temp_file(path);
}

static void test_009_disk_write_page_null_df_returns_einval(void) {
    uint8_t buf[PAGE_SIZE] = {0};
    TEST_ASSERT_EQ_INT(-EINVAL, disk_write_page(NULL, buf, 0), "NULL df should return -EINVAL");
}

static void test_010_disk_write_page_null_buf_returns_einval(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "010");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_INT(-EINVAL, disk_write_page(&df, NULL, 0), "NULL buf should return -EINVAL");
    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_011_disk_write_page_closed_df_returns_ebadf(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "011");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    disk_close(&df);

    uint8_t buf[PAGE_SIZE] = {0};
    TEST_ASSERT_EQ_INT(-EBADF, disk_write_page(&df, buf, 0), "Write to closed df should return -EBADF");
    cleanup_temp_file(path);
}

static void test_012_disk_write_page_0_updates_size_and_count(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "012");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t buf[PAGE_SIZE];
    fill_deterministic_payload(buf, PAGE_SIZE, 12);

    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, buf, 0), "Write page 0");
    TEST_ASSERT_EQ_UINT(PAGE_SIZE, df.file_size, "file_size should be 4096");
    TEST_ASSERT_EQ_UINT(1, disk_get_page_count(df), "page_count should be 1");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_013_disk_write_and_read_sequential_pages(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "013");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE];
    uint8_t rbuf[PAGE_SIZE];

    for (uint64_t p = 0; p < 10; p++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(100 + p));
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, p), "Sequential write");
    }
    TEST_ASSERT_EQ_UINT(10, disk_get_page_count(df), "10 pages written");

    for (uint64_t p = 0; p < 10; p++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(100 + p));
        memset(rbuf, 0, PAGE_SIZE);
        TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, p), "Sequential read");
        TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Read payload must match written");
    }

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_014_disk_write_sparse_page_extends_file_size(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "014");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE];
    fill_deterministic_payload(wbuf, PAGE_SIZE, 14);

    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, 5), "Sparse write at page_id 5");
    TEST_ASSERT_EQ_UINT(6 * PAGE_SIZE, df.file_size, "File size must cover pages 0..5");
    TEST_ASSERT_EQ_UINT(6, disk_get_page_count(df), "Page count must be 6");

    uint8_t rbuf[PAGE_SIZE];
    memset(rbuf, 0xFF, PAGE_SIZE);
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 0), "Sparse hole page 0 is readable");
    for (size_t i = 0; i < PAGE_SIZE; i++) {
        TEST_ASSERT_EQ_UINT(0, rbuf[i], "Sparse hole must be zero-filled");
    }

    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 5), "Read page 5");
    TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Page 5 content matches");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_015_disk_overwrite_existing_page_does_not_grow_file(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "015");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t w1[PAGE_SIZE], w2[PAGE_SIZE], rbuf[PAGE_SIZE];
    fill_deterministic_payload(w1, PAGE_SIZE, 151);
    fill_deterministic_payload(w2, PAGE_SIZE, 152);

    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, w1, 0), "Write v1");
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, w1, 1), "Write page 1");
    TEST_ASSERT_EQ_UINT(2 * PAGE_SIZE, df.file_size, "Size is 2 pages");

    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, w2, 0), "Overwrite page 0 with v2");
    TEST_ASSERT_EQ_UINT(2 * PAGE_SIZE, df.file_size, "File size must not grow on overwrite");

    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 0), "Read page 0");
    TEST_ASSERT_EQ_INT(0, memcmp(w2, rbuf, PAGE_SIZE), "Page 0 must contain v2");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_016_disk_read_page_null_df_returns_einval(void) {
    uint8_t rbuf[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(-EINVAL, disk_read_page(NULL, rbuf, 0), "NULL df returns -EINVAL");
}

static void test_017_disk_read_page_null_buf_returns_einval(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "017");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_INT(-EINVAL, disk_read_page(&df, NULL, 0), "NULL buf returns -EINVAL");
    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_018_disk_read_page_closed_df_returns_ebadf(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "018");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    disk_close(&df);

    uint8_t rbuf[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(-EBADF, disk_read_page(&df, rbuf, 0), "Read from closed df returns -EBADF");
    cleanup_temp_file(path);
}

static void test_019_disk_read_page_beyond_eof_returns_enoent(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "019");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t rbuf[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(-ENOENT, disk_read_page(&df, rbuf, 0), "Read page 0 on empty file returns -ENOENT");

    uint8_t wbuf[PAGE_SIZE] = {1};
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, 0), "Write page 0");
    TEST_ASSERT_EQ_INT(-ENOENT, disk_read_page(&df, rbuf, 1), "Read page 1 when only page 0 exists returns -ENOENT");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_020_disk_read_partial_trailing_page_returns_enoent(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "020");
    cleanup_temp_file(path);

    FILE *fp = fopen(path, "wb");
    TEST_ASSERT(fp != NULL, "Create partial file");
    uint8_t partial[100] = {0x55};
    fwrite(partial, 1, sizeof(partial), fp);
    fclose(fp);

    DiskFile df = disk_open(path);
    TEST_ASSERT(df.is_open, "Open partial file");
    TEST_ASSERT_EQ_UINT(100, df.file_size, "file_size is 100");
    TEST_ASSERT_EQ_UINT(0, disk_get_page_count(df), "Integer division page count is 0");

    uint8_t rbuf[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(-ENOENT, disk_read_page(&df, rbuf, 0), "Partial trailing page < PAGE_SIZE is rejected");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_021_disk_get_page_count_closed_file_returns_zero(void) {
    DiskFile df;
    memset(&df, 0, sizeof(df));
    df.is_open = false;
    df.file_descriptor = -1;
    df.file_size = 5 * PAGE_SIZE;
    TEST_ASSERT_EQ_UINT(0, disk_get_page_count(df), "Closed DiskFile must report 0 pages");
}

static void test_022_disk_page_id_overflow_protection(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "022");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t buf[PAGE_SIZE] = {0};
    uint64_t huge_page_id = UINT64_MAX / PAGE_SIZE + 1ULL;

    TEST_ASSERT_EQ_INT(-EOVERFLOW, disk_write_page(&df, buf, huge_page_id), "Write overflow page_id returns -EOVERFLOW");
    TEST_ASSERT_EQ_INT(-EOVERFLOW, disk_read_page(&df, buf, huge_page_id), "Read overflow page_id returns -EOVERFLOW");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_023_disk_write_and_read_reverse_order(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "023");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE], rbuf[PAGE_SIZE];

    for (int p = 7; p >= 0; p--) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(500 + p));
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, (uint64_t)p), "Reverse write");
    }
    TEST_ASSERT_EQ_UINT(8, disk_get_page_count(df), "Total 8 pages");

    for (int p = 0; p < 8; p++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(500 + p));
        TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, (uint64_t)p), "Verify page");
        TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Data integrity in reverse write");
    }

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_024_disk_persistence_across_multiple_open_close_cycles(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "024");
    cleanup_temp_file(path);

    uint8_t wbuf[PAGE_SIZE], rbuf[PAGE_SIZE];
    for (int cycle = 0; cycle < 5; cycle++) {
        DiskFile df = disk_open(path);
        TEST_ASSERT(df.is_open, "Open cycle");
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(900 + cycle));
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, (uint64_t)cycle), "Write page in cycle");
        TEST_ASSERT_EQ_INT(0, disk_close(&df), "Close cycle");
    }

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_UINT(5, disk_get_page_count(df), "5 pages persisted across 5 sessions");
    for (int cycle = 0; cycle < 5; cycle++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(900 + cycle));
        TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, (uint64_t)cycle), "Read back persisted page");
        TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Persisted content matches");
    }
    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_025_disk_write_all_zero_and_all_ff_pages(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "025");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t zeros[PAGE_SIZE], ones[PAGE_SIZE], rbuf[PAGE_SIZE];
    memset(zeros, 0x00, PAGE_SIZE);
    memset(ones, 0xFF, PAGE_SIZE);

    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, zeros, 0), "Write all-zero page");
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, ones, 1), "Write all-0xFF page");

    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 0), "Read page 0");
    TEST_ASSERT_EQ_INT(0, memcmp(zeros, rbuf, PAGE_SIZE), "Page 0 all zeros");
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 1), "Read page 1");
    TEST_ASSERT_EQ_INT(0, memcmp(ones, rbuf, PAGE_SIZE), "Page 1 all 0xFF");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_026_disk_write_50_pages_stress(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "026");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE], rbuf[PAGE_SIZE];

    for (uint64_t i = 0; i < 50; i++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(i * 31 + 7));
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, i), "Write 50 pages");
    }
    TEST_ASSERT_EQ_UINT(50, disk_get_page_count(df), "50 pages present");

    for (uint64_t i = 0; i < 50; i++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(i * 31 + 7));
        TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, i), "Read 50 pages");
        TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Verify page data");
    }

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_027_disk_interleaved_read_write_same_page(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "027");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE], rbuf[PAGE_SIZE];

    for (int iter = 0; iter < 20; iter++) {
        fill_deterministic_payload(wbuf, PAGE_SIZE, (uint32_t)(iter + 1000));
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, 0), "Overwrite page 0");
        TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 0), "Immediate read page 0");
        TEST_ASSERT_EQ_INT(0, memcmp(wbuf, rbuf, PAGE_SIZE), "Immediate read matches");
    }

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_028_disk_read_does_not_modify_file_size(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "028");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t wbuf[PAGE_SIZE] = {0x42}, rbuf[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, wbuf, 2), "Write page 2");
    uint64_t size_before = df.file_size;

    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 0), "Read page 0");
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 1), "Read page 1");
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, rbuf, 2), "Read page 2");
    TEST_ASSERT_EQ_UINT(size_before, df.file_size, "Reads must not alter file_size");

    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_029_disk_write_with_unaligned_heap_buffer(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "029");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t *raw_w = (uint8_t *)malloc(PAGE_SIZE + 16);
    uint8_t *raw_r = (uint8_t *)malloc(PAGE_SIZE + 16);
    TEST_ASSERT(raw_w != NULL && raw_r != NULL, "malloc succeeded");
    uint8_t *unaligned_w = raw_w + 3;
    uint8_t *unaligned_r = raw_r + 5;

    fill_deterministic_payload(unaligned_w, PAGE_SIZE, 2929);
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, unaligned_w, 0), "Write from unaligned buffer");
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, unaligned_r, 0), "Read into unaligned buffer");
    TEST_ASSERT_EQ_INT(0, memcmp(unaligned_w, unaligned_r, PAGE_SIZE), "Unaligned I/O integrity");

    free(raw_w);
    free(raw_r);
    disk_close(&df);
    cleanup_temp_file(path);
}

static void test_030_disk_external_fd_close_surfaces_error(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "030");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    TEST_ASSERT(df.is_open, "Open succeeded");
    close(df.file_descriptor);

    uint8_t buf[PAGE_SIZE] = {0};
    int rc = disk_write_page(&df, buf, 0);
    TEST_ASSERT(rc < 0, "Write to externally closed fd must return negative error");
    df.is_open = false;
    df.file_descriptor = -1;
    pthread_mutex_destroy(&df.lock);
    cleanup_temp_file(path);
}

/* ============================================================================
 * GROUP B: Slotted Page Initialization & Lifecycle Tests (031 - 037)
 * ============================================================================ */

static void test_031_page_init_null_returns_einval(void) {
    TEST_ASSERT_EQ_INT(-EINVAL, page_init(NULL), "page_init(NULL) must return -EINVAL");
}

static void test_032_page_init_sets_header_defaults(void) {
    uint8_t page[PAGE_SIZE];
    memset(page, 0xFF, PAGE_SIZE);

    TEST_ASSERT_EQ_INT(0, page_init(page), "page_init succeeds");
    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(PAGE_SIZE, hdr->free_space_ptr, "free_space_ptr initialized to PAGE_SIZE");
    TEST_ASSERT_EQ_UINT(0, hdr->slot_count, "slot_count initialized to 0");
    TEST_ASSERT_EQ_UINT(0, hdr->reserved, "reserved initialized to 0");
}

static void test_033_page_init_zeroes_entire_buffer(void) {
    uint8_t page[PAGE_SIZE];
    memset(page, 0xAA, PAGE_SIZE);
    TEST_ASSERT_EQ_INT(0, page_init(page), "page_init succeeds");

    for (size_t i = sizeof(PageHeader); i < PAGE_SIZE; i++) {
        TEST_ASSERT_EQ_UINT(0, page[i], "Bytes past header must be zeroed");
    }
}

static void test_034_page_free_null_returns_einval(void) {
    TEST_ASSERT_EQ_INT(-EINVAL, page_free(NULL), "page_free(NULL) returns -EINVAL");
}

static void test_035_page_free_heap_allocated_page(void) {
    uint8_t *heap_page = (uint8_t *)malloc(PAGE_SIZE);
    TEST_ASSERT(heap_page != NULL, "malloc page");
    TEST_ASSERT_EQ_INT(0, page_init(heap_page), "init heap page");
    TEST_ASSERT_EQ_INT(0, page_free(heap_page), "free heap page");
}

static void test_036_struct_sizes_match_spec(void) {
    TEST_ASSERT_EQ_UINT(8, sizeof(PageHeader), "PageHeader must be packed 8 bytes");
    TEST_ASSERT_EQ_UINT(8, sizeof(SlotEntry), "SlotEntry must be packed 8 bytes");
    TEST_ASSERT_EQ_UINT(4096, PAGE_SIZE, "PAGE_SIZE must be 4096");
    TEST_ASSERT_EQ_UINT(4080, MAX_PAYLOAD_SIZE, "MAX_PAYLOAD_SIZE must be 4080");
}

static void test_037_reinit_used_page_resets_state(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[32] = {0x11};
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, data, sizeof(data), &slot_id), "Write record");

    TEST_ASSERT_EQ_INT(0, page_init(page), "Re-init page");
    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(0, hdr->slot_count, "slot_count reset to 0");
    TEST_ASSERT_EQ_UINT(PAGE_SIZE, hdr->free_space_ptr, "free_space_ptr reset to 4096");
}

/* ============================================================================
 * GROUP C: Record Write & Read Tests (038 - 050)
 * ============================================================================ */

static void test_038_write_record_null_args_return_einval(void) {
    uint8_t page[PAGE_SIZE];
    uint8_t data[10] = {1};
    uint16_t slot_id = 0;
    page_init(page);

    TEST_ASSERT_EQ_INT(-EINVAL, page_write_record(NULL, data, 10, &slot_id), "NULL page_buf returns -EINVAL");
    TEST_ASSERT_EQ_INT(-EINVAL, page_write_record(page, NULL, 10, &slot_id), "NULL wr_buf returns -EINVAL");
    TEST_ASSERT_EQ_INT(-EINVAL, page_write_record(page, data, 10, NULL), "NULL out_slot_id returns -EINVAL");
}

static void test_039_write_record_zero_length_returns_emsgsize(void) {
    uint8_t page[PAGE_SIZE];
    uint8_t data[10] = {1};
    uint16_t slot_id = 0;
    page_init(page);

    TEST_ASSERT_EQ_INT(-EMSGSIZE, page_write_record(page, data, 0, &slot_id), "0-byte payload returns -EMSGSIZE");
}

static void test_040_write_record_exceeding_max_payload_returns_emsgsize(void) {
    uint8_t page[PAGE_SIZE];
    uint8_t data[PAGE_SIZE] = {1};
    uint16_t slot_id = 0;
    page_init(page);

    TEST_ASSERT_EQ_INT(-EMSGSIZE, page_write_record(page, data, MAX_PAYLOAD_SIZE + 1, &slot_id),
                       "Payload > MAX_PAYLOAD_SIZE returns -EMSGSIZE");
}

static void test_041_write_single_byte_record_and_read_back(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t val = 0x7E;
    uint16_t slot_id = 99;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, &val, 1, &slot_id), "Write 1-byte record");
    TEST_ASSERT_EQ_UINT(0, slot_id, "First slot_id must be 0");

    PageHeader *hdr = (PageHeader *)page;
    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    TEST_ASSERT_EQ_UINT(1, hdr->slot_count, "slot_count is 1");
    TEST_ASSERT_EQ_UINT(PAGE_SIZE - 1, hdr->free_space_ptr, "free_space_ptr is 4095");
    TEST_ASSERT_EQ_UINT(PAGE_SIZE - 1, slots[0].offset, "offset is 4095");
    TEST_ASSERT_EQ_UINT(1, slots[0].length, "length is 1");
    TEST_ASSERT_EQ_UINT(0, slots[0].is_deleted, "is_deleted is 0");

    uint8_t out_buf[16] = {0};
    uint16_t out_len = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, slot_id, out_buf, sizeof(out_buf), &out_len), "Get 1-byte record");
    TEST_ASSERT_EQ_UINT(1, out_len, "out_len is 1");
    TEST_ASSERT_EQ_UINT(0x7E, out_buf[0], "Payload byte matches");
}

static void test_042_write_max_payload_size_record_fills_exact_page(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t payload[MAX_PAYLOAD_SIZE];
    fill_deterministic_payload(payload, MAX_PAYLOAD_SIZE, 42);
    uint16_t slot_id = 0;

    TEST_ASSERT_EQ_INT(0, page_write_record(page, payload, MAX_PAYLOAD_SIZE, &slot_id), "Write MAX_PAYLOAD_SIZE record");
    TEST_ASSERT_EQ_UINT(0, slot_id, "slot_id is 0");

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(1, hdr->slot_count, "slot_count is 1");
    TEST_ASSERT_EQ_UINT(sizeof(PageHeader) + sizeof(SlotEntry), hdr->free_space_ptr, "Zero free bytes left");

    uint8_t extra = 0xAA;
    TEST_ASSERT_EQ_INT(-ENOSPC, page_write_record(page, &extra, 1, &slot_id), "Next write returns -ENOSPC");

    uint8_t rbuf[MAX_PAYLOAD_SIZE];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, 0, rbuf, sizeof(rbuf), &rlen), "Read max record");
    TEST_ASSERT_EQ_UINT(MAX_PAYLOAD_SIZE, rlen, "Length is MAX_PAYLOAD_SIZE");
    TEST_ASSERT_EQ_INT(0, memcmp(payload, rbuf, MAX_PAYLOAD_SIZE), "Payload matches");
}

static void test_043_write_multiple_variable_length_records(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    const uint16_t lens[] = {5, 17, 64, 128, 255, 512, 1024};
    const size_t count = sizeof(lens) / sizeof(lens[0]);
    uint8_t expected[7][1024];

    for (size_t i = 0; i < count; i++) {
        fill_deterministic_payload(expected[i], lens[i], (uint32_t)(430 + i));
        uint16_t slot_id = 0;
        TEST_ASSERT_EQ_INT(0, page_write_record(page, expected[i], lens[i], &slot_id), "Write variable record");
        TEST_ASSERT_EQ_UINT(i, slot_id, "Sequential slot_id matches index");
    }

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(count, hdr->slot_count, "slot_count matches");

    for (size_t i = 0; i < count; i++) {
        uint8_t rbuf[1024];
        uint16_t rlen = 0;
        TEST_ASSERT_EQ_INT(0, page_get_record(page, (uint16_t)i, rbuf, sizeof(rbuf), &rlen), "Read variable record");
        TEST_ASSERT_EQ_UINT(lens[i], rlen, "Length matches");
        TEST_ASSERT_EQ_INT(0, memcmp(expected[i], rbuf, lens[i]), "Content matches");
    }
}

static void test_044_fill_page_with_small_records_until_enospc(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t payload[24];
    uint16_t slot_id = 0;
    int inserted = 0;

    while (1) {
        fill_deterministic_payload(payload, sizeof(payload), (uint32_t)inserted);
        int rc = page_write_record(page, payload, sizeof(payload), &slot_id);
        if (rc == -ENOSPC) {
            break;
        }
        TEST_ASSERT_EQ_INT(0, rc, "Insert succeeds until full");
        TEST_ASSERT_EQ_UINT((uint16_t)inserted, slot_id, "slot_id increments sequentially");
        inserted++;
        TEST_ASSERT(inserted <= 200, "Loop must terminate");
    }

    TEST_ASSERT_EQ_INT(127, inserted, "Expected exactly 127 records of 24 bytes + 8-byte slot");

    for (int i = 0; i < inserted; i++) {
        uint8_t exp[24], rbuf[24];
        uint16_t rlen = 0;
        fill_deterministic_payload(exp, sizeof(exp), (uint32_t)i);
        TEST_ASSERT_EQ_INT(0, page_get_record(page, (uint16_t)i, rbuf, sizeof(rbuf), &rlen), "Read back record");
        TEST_ASSERT_EQ_UINT(24, rlen, "Length is 24");
        TEST_ASSERT_EQ_INT(0, memcmp(exp, rbuf, 24), "Content matches");
    }
}

static void test_045_exact_boundary_when_payload_fits_but_slot_does_not(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t big[4070];
    memset(big, 0x33, sizeof(big));
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, big, sizeof(big), &slot_id), "Insert 4070B");

    uint8_t small[5] = {1, 2, 3, 4, 5};
    TEST_ASSERT_EQ_INT(-ENOSPC, page_write_record(page, small, sizeof(small), &slot_id),
                       "5B payload + 8B slot exceeds 10B free space -> -ENOSPC");

    uint8_t tiny[2] = {9, 8};
    TEST_ASSERT_EQ_INT(0, page_write_record(page, tiny, sizeof(tiny), &slot_id),
                       "2B payload + 8B slot == 10B free space -> succeeds");
    TEST_ASSERT_EQ_UINT(1, slot_id, "Second record gets slot_id 1");
}

static void test_046_get_record_null_args_return_einval(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t buf[32];
    uint16_t len = 0;

    TEST_ASSERT_EQ_INT(-EINVAL, page_get_record(NULL, 0, buf, sizeof(buf), &len), "NULL page_buf");
    TEST_ASSERT_EQ_INT(-EINVAL, page_get_record(page, 0, NULL, sizeof(buf), &len), "NULL record_buf");
    TEST_ASSERT_EQ_INT(-EINVAL, page_get_record(page, 0, buf, sizeof(buf), NULL), "NULL out_length");
}

static void test_047_get_record_invalid_slot_id_returns_enoent(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t buf[32];
    uint16_t len = 0;

    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, 0, buf, sizeof(buf), &len), "Empty page slot 0 -> -ENOENT");
    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, 65535, buf, sizeof(buf), &len), "Max uint16 slot -> -ENOENT");

    uint8_t data[10] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 10, &slot_id);
    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, 1, buf, sizeof(buf), &len), "slot_id == slot_count -> -ENOENT");
}

static void test_048_get_record_small_buffer_returns_enobufs(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t data[50];
    fill_deterministic_payload(data, sizeof(data), 48);
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, data, sizeof(data), &slot_id), "Write 50B");

    uint8_t small_buf[49];
    uint16_t out_len = 0;
    TEST_ASSERT_EQ_INT(-ENOBUFS, page_get_record(page, slot_id, small_buf, sizeof(small_buf), &out_len),
                       "49B cap for 50B record must return -ENOBUFS");

    uint8_t exact_buf[50];
    TEST_ASSERT_EQ_INT(0, page_get_record(page, slot_id, exact_buf, sizeof(exact_buf), &out_len),
                       "Exact 50B cap succeeds");
    TEST_ASSERT_EQ_UINT(50, out_len, "out_len is 50");
    TEST_ASSERT_EQ_INT(0, memcmp(data, exact_buf, 50), "Exact buffer content matches");
}

static void test_049_get_record_zero_cap_returns_enobufs(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t data[4] = {1, 2, 3, 4};
    uint16_t slot_id = 0;
    page_write_record(page, data, 4, &slot_id);

    uint8_t dummy = 0;
    uint16_t out_len = 0;
    TEST_ASSERT_EQ_INT(-ENOBUFS, page_get_record(page, slot_id, &dummy, 0, &out_len), "0 cap returns -ENOBUFS");
}

static void test_050_write_binary_payload_with_embedded_nulls(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t bin[16] = {0x00, 0xFF, 0x00, 0x01, 0x00, 0x00, 0x7F, 0x80,
                       0x00, 0xAA, 0x55, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, bin, sizeof(bin), &slot_id), "Write binary payload");

    uint8_t rbuf[32];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, slot_id, rbuf, sizeof(rbuf), &rlen), "Read binary payload");
    TEST_ASSERT_EQ_UINT(16, rlen, "Length is 16");
    TEST_ASSERT_EQ_INT(0, memcmp(bin, rbuf, 16), "Embedded nulls preserved");
}

/* ============================================================================
 * GROUP D: Deletion & Slot Reuse Tests (051 - 062)
 * ============================================================================ */

static void test_051_delete_record_null_page_returns_einval(void) {
    TEST_ASSERT_EQ_INT(-EINVAL, page_delete_record(NULL, 0), "NULL page_buf returns -EINVAL");
}

static void test_052_delete_record_invalid_slot_returns_enoent(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    TEST_ASSERT_EQ_INT(-ENOENT, page_delete_record(page, 0), "Delete on empty page returns -ENOENT");
    TEST_ASSERT_EQ_INT(-ENOENT, page_delete_record(page, 50000), "Delete huge out-of-range slot returns -ENOENT");
}

static void test_053_delete_record_marks_tombstone_and_blocks_get(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t data[20] = {0x5A};
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, data, sizeof(data), &slot_id), "Write record");
    TEST_ASSERT_EQ_INT(0, page_delete_record(page, slot_id), "Delete record");

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    TEST_ASSERT_EQ_UINT(1, slots[slot_id].is_deleted, "Slot marked is_deleted = 1");

    uint8_t rbuf[32];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, slot_id, rbuf, sizeof(rbuf), &rlen),
                       "Deleted record cannot be read");
}

static void test_054_double_delete_returns_enoent(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t data[20] = {0x5A};
    uint16_t slot_id = 0;
    page_write_record(page, data, sizeof(data), &slot_id);

    TEST_ASSERT_EQ_INT(0, page_delete_record(page, slot_id), "First delete succeeds");
    TEST_ASSERT_EQ_INT(-ENOENT, page_delete_record(page, slot_id), "Second delete returns -ENOENT");
}

static void test_055_delete_middle_record_preserves_neighbors(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t r0[30], r1[40], r2[50];
    fill_deterministic_payload(r0, 30, 550);
    fill_deterministic_payload(r1, 40, 551);
    fill_deterministic_payload(r2, 50, 552);
    uint16_t s0 = 0, s1 = 0, s2 = 0;

    page_write_record(page, r0, 30, &s0);
    page_write_record(page, r1, 40, &s1);
    page_write_record(page, r2, 50, &s2);

    TEST_ASSERT_EQ_INT(0, page_delete_record(page, s1), "Delete middle slot 1");

    uint8_t buf[64];
    uint16_t len = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s0, buf, sizeof(buf), &len), "Slot 0 intact");
    TEST_ASSERT_EQ_UINT(30, len, "Slot 0 len 30");
    TEST_ASSERT_EQ_INT(0, memcmp(r0, buf, 30), "Slot 0 data intact");

    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, s1, buf, sizeof(buf), &len), "Slot 1 deleted");

    TEST_ASSERT_EQ_INT(0, page_get_record(page, s2, buf, sizeof(buf), &len), "Slot 2 intact");
    TEST_ASSERT_EQ_UINT(50, len, "Slot 2 len 50");
    TEST_ASSERT_EQ_INT(0, memcmp(r2, buf, 50), "Slot 2 data intact");
}

static void test_056_reuse_deleted_slot_with_equal_size_record(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t d1[64], d2[64];
    fill_deterministic_payload(d1, 64, 561);
    fill_deterministic_payload(d2, 64, 562);
    uint16_t slot1 = 0, slot2 = 0;

    page_write_record(page, d1, 64, &slot1);
    PageHeader *hdr = (PageHeader *)page;
    uint16_t ptr_before = hdr->free_space_ptr;

    TEST_ASSERT_EQ_INT(0, page_delete_record(page, slot1), "Delete slot 0");
    TEST_ASSERT_EQ_INT(0, page_write_record(page, d2, 64, &slot2), "Insert equal-size record");

    TEST_ASSERT_EQ_UINT(slot1, slot2, "Reused exact same slot_id 0");
    TEST_ASSERT_EQ_UINT(1, hdr->slot_count, "slot_count stays 1");
    TEST_ASSERT_EQ_UINT(ptr_before, hdr->free_space_ptr, "free_space_ptr unchanged on in-place reuse");

    uint8_t rbuf[64];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, slot2, rbuf, sizeof(rbuf), &rlen), "Read reused slot");
    TEST_ASSERT_EQ_INT(0, memcmp(d2, rbuf, 64), "New data present");
}

static void test_057_reuse_deleted_slot_with_smaller_record(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t d1[100], d2[40];
    fill_deterministic_payload(d1, 100, 571);
    fill_deterministic_payload(d2, 40, 572);
    uint16_t s1 = 0, s2 = 0;

    page_write_record(page, d1, 100, &s1);
    page_delete_record(page, s1);

    TEST_ASSERT_EQ_INT(0, page_write_record(page, d2, 40, &s2), "Insert smaller record into deleted slot");
    TEST_ASSERT_EQ_UINT(s1, s2, "Reused slot_id 0");

    PageHeader *hdr = (PageHeader *)page;
    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    TEST_ASSERT_EQ_UINT(1, hdr->slot_count, "slot_count remains 1");
    TEST_ASSERT_EQ_UINT(40, slots[0].length, "Slot length updated to 40");
    TEST_ASSERT_EQ_UINT(0, slots[0].is_deleted, "Slot marked active");

    uint8_t rbuf[64];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s2, rbuf, sizeof(rbuf), &rlen), "Read smaller reused record");
    TEST_ASSERT_EQ_UINT(40, rlen, "Length is 40");
    TEST_ASSERT_EQ_INT(0, memcmp(d2, rbuf, 40), "Data matches");
}

static void test_058_larger_record_skips_too_small_deleted_slot_and_allocates_new_slot(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t small[30], large[80];
    fill_deterministic_payload(small, 30, 581);
    fill_deterministic_payload(large, 80, 582);
    uint16_t s_small = 0, s_large = 0;

    page_write_record(page, small, 30, &s_small);
    page_delete_record(page, s_small);

    TEST_ASSERT_EQ_INT(0, page_write_record(page, large, 80, &s_large), "Insert larger record");
    TEST_ASSERT_EQ_UINT(1, s_large, "Larger record gets new slot_id 1");

    PageHeader *hdr = (PageHeader *)page;
    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    TEST_ASSERT_EQ_UINT(2, hdr->slot_count, "New slot allocated -> slot_count is 2");
    TEST_ASSERT_EQ_UINT(1, slots[0].is_deleted, "Slot 0 remains deleted");
    TEST_ASSERT_EQ_UINT(0, slots[1].is_deleted, "Slot 1 is active");

    uint8_t rbuf[100];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s_large, rbuf, sizeof(rbuf), &rlen), "Read slot 1");
    TEST_ASSERT_EQ_UINT(80, rlen, "Length is 80");
    TEST_ASSERT_EQ_INT(0, memcmp(large, rbuf, 80), "Data matches");
}

static void test_059_first_fit_selects_earliest_fitting_deleted_slot(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t r0[20], r1[80], r2[120], ins[60];
    fill_deterministic_payload(r0, 20, 5901);
    fill_deterministic_payload(r1, 80, 5902);
    fill_deterministic_payload(r2, 120, 5903);
    fill_deterministic_payload(ins, 60, 5904);
    uint16_t s0 = 0, s1 = 0, s2 = 0, s_ins = 99;

    page_write_record(page, r0, 20, &s0);
    page_write_record(page, r1, 80, &s1);
    page_write_record(page, r2, 120, &s2);

    page_delete_record(page, s0); /* 20B < 60B: too small */
    page_delete_record(page, s1); /* 80B >= 60B: first fit */
    page_delete_record(page, s2); /* 120B >= 60B: second fit */

    TEST_ASSERT_EQ_INT(0, page_write_record(page, ins, 60, &s_ins), "Insert 60B record");
    TEST_ASSERT_EQ_UINT(s1, s_ins, "Must pick first-fit slot 1 over slot 2");
}

static void test_060_inplace_reusable_slot_preferred_over_compacted_slot(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t r0[30], r1[100], ins[70];
    fill_deterministic_payload(r0, 30, 6001);
    fill_deterministic_payload(r1, 100, 6002);
    fill_deterministic_payload(ins, 70, 6003);
    uint16_t s0 = 0, s1 = 0, s_ins = 99;

    page_write_record(page, r0, 30, &s0);
    page_delete_record(page, s0);
    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact zeroes slot 0");

    page_write_record(page, r1, 100, &s1);
    page_delete_record(page, s1); /* Uncompacted deleted slot with 100B capacity */

    PageHeader *hdr = (PageHeader *)page;
    uint16_t free_ptr_before = hdr->free_space_ptr;

    TEST_ASSERT_EQ_INT(0, page_write_record(page, ins, 70, &s_ins), "Insert 70B record");
    TEST_ASSERT_EQ_UINT(s1, s_ins, "In-place slot 1 reused without consuming extra free_space_ptr");
    TEST_ASSERT_EQ_UINT(free_ptr_before, hdr->free_space_ptr, "free_space_ptr unchanged");
}

static void test_061_shrink_then_grow_same_slot_triggers_compaction(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t big[2000], small[500], med[1200];
    fill_deterministic_payload(big, 2000, 591);
    fill_deterministic_payload(small, 500, 592);
    fill_deterministic_payload(med, 1200, 593);
    uint16_t s0 = 0, s1 = 0, s_reused = 0, s_med = 0;

    page_write_record(page, big, 2000, &s0);
    page_write_record(page, big, 2000, &s1);

    page_delete_record(page, s0);
    TEST_ASSERT_EQ_INT(0, page_write_record(page, small, 500, &s_reused), "Reuse slot 0 with 500B");
    TEST_ASSERT_EQ_UINT(s0, s_reused, "Reused slot 0");

    page_delete_record(page, s0);
    TEST_ASSERT_EQ_INT(0, page_write_record(page, med, 1200, &s_med),
                       "Reclaim fragmented space via auto-compaction");
    TEST_ASSERT_EQ_UINT(s0, s_med, "Compacted slot 0 reused");

    uint8_t rbuf[2000];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s1, rbuf, sizeof(rbuf), &rlen), "Slot 1 intact");
    TEST_ASSERT_EQ_UINT(2000, rlen, "Slot 1 len 2000");
    TEST_ASSERT_EQ_INT(0, memcmp(big, rbuf, 2000), "Slot 1 data intact");

    TEST_ASSERT_EQ_INT(0, page_get_record(page, s_med, rbuf, sizeof(rbuf), &rlen), "New 1200B record intact");
    TEST_ASSERT_EQ_UINT(1200, rlen, "New record len 1200");
    TEST_ASSERT_EQ_INT(0, memcmp(med, rbuf, 1200), "New record data intact");
}

static void test_062_full_page_with_deleted_slot_returns_enospc_when_not_enough_bytes(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t a[3000], b[1000], too_big[1073];
    memset(a, 0x11, sizeof(a));
    memset(b, 0x22, sizeof(b));
    memset(too_big, 0x33, sizeof(too_big));
    uint16_t sa = 0, sb = 0, sc = 0;

    TEST_ASSERT_EQ_INT(0, page_write_record(page, a, 3000, &sa), "Write 3000B");
    TEST_ASSERT_EQ_INT(0, page_write_record(page, b, 1000, &sb), "Write 1000B");
    TEST_ASSERT_EQ_INT(0, page_delete_record(page, sb), "Delete 1000B");

    /* Exact free space after compaction = 4096 - 8 (hdr) - 16 (2 slots) - 3000 = 1072 bytes */
    TEST_ASSERT_EQ_INT(-ENOSPC, page_write_record(page, too_big, 1073, &sc),
                       "1073B exceeds 1072B exact free space -> -ENOSPC");
    TEST_ASSERT_EQ_INT(0, page_write_record(page, too_big, 1072, &sc),
                       "1072B fits exact free space after compaction");
    TEST_ASSERT_EQ_UINT(sb, sc, "Reused compacted slot 1");
}

/* ============================================================================
 * GROUP E: Compaction & Auto-Defragmentation Tests (063 - 069)
 * ============================================================================ */

static void test_063_page_compact_null_returns_einval(void) {
    TEST_ASSERT_EQ_INT(-EINVAL, page_compact(NULL), "page_compact(NULL) returns -EINVAL");
}

static void test_064_page_compact_empty_page_is_noop(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact empty page succeeds");

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(PAGE_SIZE, hdr->free_space_ptr, "free_space_ptr stays 4096");
    TEST_ASSERT_EQ_UINT(0, hdr->slot_count, "slot_count stays 0");
}

static void test_065_page_compact_all_deleted_reclaims_all_payload_space(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t data[100] = {0x77};
    uint16_t slots_arr[10];
    for (int i = 0; i < 10; i++) {
        page_write_record(page, data, 100, &slots_arr[i]);
    }
    for (int i = 0; i < 10; i++) {
        page_delete_record(page, slots_arr[i]);
    }

    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact page with all records deleted");

    PageHeader *hdr = (PageHeader *)page;
    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    TEST_ASSERT_EQ_UINT(PAGE_SIZE, hdr->free_space_ptr, "All payload space reclaimed to 4096");
    TEST_ASSERT_EQ_UINT(10, hdr->slot_count, "slot_count preserved to keep slot_id stability");
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_EQ_UINT(1, slots[i].is_deleted, "Slot stays deleted");
        TEST_ASSERT_EQ_UINT(0, slots[i].offset, "Offset zeroed");
        TEST_ASSERT_EQ_UINT(0, slots[i].length, "Length zeroed");
    }
}

static void test_066_page_compact_preserves_slot_ids_of_live_records(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t recs[6][80];
    uint16_t sids[6];
    for (int i = 0; i < 6; i++) {
        fill_deterministic_payload(recs[i], 80, (uint32_t)(630 + i));
        page_write_record(page, recs[i], 80, &sids[i]);
    }

    page_delete_record(page, sids[0]);
    page_delete_record(page, sids[2]);
    page_delete_record(page, sids[4]);

    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact page");

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(PAGE_SIZE - 3 * 80, hdr->free_space_ptr, "free_space_ptr packed to 3 * 80 bytes");

    for (int i = 0; i < 6; i++) {
        uint8_t rbuf[100];
        uint16_t rlen = 0;
        if (i % 2 == 0) {
            TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, sids[i], rbuf, sizeof(rbuf), &rlen),
                               "Even slot still deleted");
        } else {
            TEST_ASSERT_EQ_INT(0, page_get_record(page, sids[i], rbuf, sizeof(rbuf), &rlen),
                               "Odd slot_id unchanged after compact");
            TEST_ASSERT_EQ_UINT(80, rlen, "Length is 80");
            TEST_ASSERT_EQ_INT(0, memcmp(recs[i], rbuf, 80), "Data intact after compact");
        }
    }
}

static void test_067_auto_compaction_triggered_by_fragmented_writes(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t chunk[500];
    uint16_t sids[7];
    for (int i = 0; i < 7; i++) {
        fill_deterministic_payload(chunk, 500, (uint32_t)(640 + i));
        TEST_ASSERT_EQ_INT(0, page_write_record(page, chunk, 500, &sids[i]), "Insert 500B chunk");
    }

    page_delete_record(page, sids[1]);
    page_delete_record(page, sids[3]);
    page_delete_record(page, sids[5]);

    uint8_t large[1400];
    fill_deterministic_payload(large, 1400, 6499);
    uint16_t s_large = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, large, 1400, &s_large),
                       "Auto-compaction reclaims fragmented holes for 1400B record");
    TEST_ASSERT_EQ_UINT(sids[1], s_large, "Reused first compacted deleted slot 1");

    uint8_t rbuf[1500];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s_large, rbuf, sizeof(rbuf), &rlen), "Read 1400B record");
    TEST_ASSERT_EQ_UINT(1400, rlen, "Length is 1400");
    TEST_ASSERT_EQ_INT(0, memcmp(large, rbuf, 1400), "1400B data intact");

    int live[] = {0, 2, 4, 6};
    for (size_t k = 0; k < 4; k++) {
        int idx = live[k];
        fill_deterministic_payload(chunk, 500, (uint32_t)(640 + idx));
        TEST_ASSERT_EQ_INT(0, page_get_record(page, sids[idx], rbuf, sizeof(rbuf), &rlen), "Live chunk intact");
        TEST_ASSERT_EQ_UINT(500, rlen, "Chunk len 500");
        TEST_ASSERT_EQ_INT(0, memcmp(chunk, rbuf, 500), "Chunk data intact");
    }
}

static void test_068_reuse_compacted_zero_offset_slot_on_subsequent_write(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t d0[100], d1[100], d2[250];
    fill_deterministic_payload(d0, 100, 650);
    fill_deterministic_payload(d1, 100, 651);
    fill_deterministic_payload(d2, 250, 652);
    uint16_t s0 = 0, s1 = 0, s2 = 0;

    page_write_record(page, d0, 100, &s0);
    page_write_record(page, d1, 100, &s1);
    page_delete_record(page, s0);

    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact page");

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(2, hdr->slot_count, "slot_count is 2");

    TEST_ASSERT_EQ_INT(0, page_write_record(page, d2, 250, &s2), "Write 250B record");
    TEST_ASSERT_EQ_UINT(s0, s2, "Compacted slot 0 was reused instead of growing slot_count");
    TEST_ASSERT_EQ_UINT(2, hdr->slot_count, "Compacted slot 0 reused -> slot_count remains 2");

    uint8_t rbuf[300];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(page, s2, rbuf, sizeof(rbuf), &rlen), "Read slot 0");
    TEST_ASSERT_EQ_UINT(250, rlen, "Length is 250");
    TEST_ASSERT_EQ_INT(0, memcmp(d2, rbuf, 250), "Data matches");
}

static void test_069_repeated_compaction_is_idempotent(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t a[120], b[240], c[60];
    fill_deterministic_payload(a, 120, 661);
    fill_deterministic_payload(b, 240, 662);
    fill_deterministic_payload(c, 60, 663);
    uint16_t sa = 0, sb = 0, sc = 0;

    page_write_record(page, a, 120, &sa);
    page_write_record(page, b, 240, &sb);
    page_write_record(page, c, 60, &sc);
    page_delete_record(page, sb);

    TEST_ASSERT_EQ_INT(0, page_compact(page), "First compact");
    uint8_t snapshot[PAGE_SIZE];
    memcpy(snapshot, page, PAGE_SIZE);

    TEST_ASSERT_EQ_INT(0, page_compact(page), "Second compact");
    TEST_ASSERT_EQ_INT(0, memcmp(snapshot, page, PAGE_SIZE), "Second compact produces identical byte layout");
}

/* ============================================================================
 * GROUP F: Corruption & Bounds Validation Tests (070 - 077)
 * ============================================================================ */

static void test_070_corrupted_header_free_space_ptr_above_page_size(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    PageHeader *hdr = (PageHeader *)page;
    hdr->free_space_ptr = PAGE_SIZE + 1;

    uint8_t data[10] = {1};
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(-EIO, page_write_record(page, data, 10, &slot_id), "Corrupt free_space_ptr > PAGE_SIZE -> -EIO");
}

static void test_071_corrupted_header_free_space_ptr_below_slot_array(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    PageHeader *hdr = (PageHeader *)page;
    hdr->slot_count = 10;
    hdr->free_space_ptr = sizeof(PageHeader) + 5 * sizeof(SlotEntry);

    uint8_t data[10] = {1};
    uint16_t slot_id = 0;
    TEST_ASSERT_EQ_INT(-EIO, page_write_record(page, data, 10, &slot_id), "Overlapping header/free_space_ptr -> -EIO");
}

static void test_072_corrupted_slot_offset_out_of_bounds_on_get(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[20] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 20, &slot_id);

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    slots[0].offset = PAGE_SIZE - 5;

    uint8_t rbuf[32];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(-EIO, page_get_record(page, slot_id, rbuf, sizeof(rbuf), &rlen),
                       "Slot offset + length > PAGE_SIZE -> -EIO");
}

static void test_073_corrupted_slot_offset_below_free_space_ptr_on_get(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[20] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 20, &slot_id);

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    slots[0].offset = 100;

    uint8_t rbuf[32];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(-EIO, page_get_record(page, slot_id, rbuf, sizeof(rbuf), &rlen),
                       "Slot offset < free_space_ptr -> -EIO");
}

static void test_074_corrupted_slot_on_delete_returns_eio(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[20] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 20, &slot_id);

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    slots[0].offset = 50;

    TEST_ASSERT_EQ_INT(-EIO, page_delete_record(page, slot_id), "Corrupted slot on delete -> -EIO");
}

static void test_075_corrupted_deleted_slot_on_reuse_returns_eio(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[30] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 30, &slot_id);
    page_delete_record(page, slot_id);

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    slots[0].offset = 10; /* Corrupt offset below free_space_ptr */

    TEST_ASSERT_EQ_INT(-EIO, page_write_record(page, data, 20, &slot_id),
                       "Corrupted offset on reusable slot -> -EIO");
}

static void test_076_corrupted_slot_count_overflow_on_compact_returns_eio(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    PageHeader *hdr = (PageHeader *)page;
    hdr->slot_count = 1000;

    TEST_ASSERT_EQ_INT(-EIO, page_compact(page), "Excessive slot_count > PAGE_SIZE on compact -> -EIO");
}

static void test_077_corrupted_live_slot_bounds_on_compact_returns_eio(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t data[20] = {1};
    uint16_t slot_id = 0;
    page_write_record(page, data, 20, &slot_id);

    SlotEntry *slots = (SlotEntry *)(page + sizeof(PageHeader));
    slots[0].offset = PAGE_SIZE - 5;

    TEST_ASSERT_EQ_INT(-EIO, page_compact(page), "Live slot offset + length > PAGE_SIZE on compact -> -EIO");
}

/* ============================================================================
 * GROUP G: Integration & Stress Tests — DiskManager + StorageEngine (078 - 083)
 * ============================================================================ */

static void test_078_integration_write_slotted_page_to_disk_and_reload(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "078");
    cleanup_temp_file(path);

    uint8_t page[PAGE_SIZE];
    page_init(page);

    const char *msgs[] = {
        "row_0: Alice | 1000",
        "row_1: Bob | 2500",
        "row_2: Charlie | 9999"
    };
    uint16_t sids[3];
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQ_INT(0, page_write_record(page, (uint8_t *)msgs[i], (uint16_t)(strlen(msgs[i]) + 1), &sids[i]),
                           "Insert row");
        TEST_ASSERT_EQ_UINT((uint16_t)i, sids[i], "Sequential slot_id");
    }

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 0), "Flush page 0 to disk");
    TEST_ASSERT_EQ_INT(0, disk_close(&df), "Close DB");

    DiskFile df2 = disk_open(path);
    uint8_t loaded_page[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df2, loaded_page, 0), "Load page 0 from disk");

    for (int i = 0; i < 3; i++) {
        uint8_t rbuf[128];
        uint16_t rlen = 0;
        TEST_ASSERT_EQ_INT(0, page_get_record(loaded_page, sids[i], rbuf, sizeof(rbuf), &rlen), "Get row from disk page");
        TEST_ASSERT_EQ_INT(0, strcmp(msgs[i], (char *)rbuf), "Row content survived disk round-trip");
    }

    disk_close(&df2);
    cleanup_temp_file(path);
}

static void test_079_integration_multi_page_database_crud(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "079");
    cleanup_temp_file(path);

    DiskFile df = disk_open(path);
    uint8_t page[PAGE_SIZE];

    for (uint64_t pid = 0; pid < 4; pid++) {
        page_init(page);
        for (int r = 0; r < 10; r++) {
            uint8_t rec[128];
            fill_deterministic_payload(rec, sizeof(rec), (uint32_t)(pid * 100 + r));
            uint16_t sid = 0;
            TEST_ASSERT_EQ_INT(0, page_write_record(page, rec, sizeof(rec), &sid), "Insert record");
            TEST_ASSERT_EQ_UINT((uint16_t)r, sid, "Slot ID matches");
        }
        TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, pid), "Write page");
    }

    TEST_ASSERT_EQ_INT(0, disk_read_page(&df, page, 2), "Read page 2");
    TEST_ASSERT_EQ_INT(0, page_delete_record(page, 4), "Delete slot 4 on page 2");
    TEST_ASSERT_EQ_INT(0, page_compact(page), "Compact page 2");
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 2), "Write updated page 2");
    TEST_ASSERT_EQ_INT(0, disk_close(&df), "Close DB");

    DiskFile df2 = disk_open(path);
    TEST_ASSERT_EQ_UINT(4, disk_get_page_count(df2), "4 pages on disk");
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df2, page, 2), "Reload page 2");

    uint8_t rbuf[128], exp[128];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(page, 4, rbuf, sizeof(rbuf), &rlen), "Slot 4 stays deleted");

    fill_deterministic_payload(exp, sizeof(exp), 2 * 100 + 9);
    TEST_ASSERT_EQ_INT(0, page_get_record(page, 9, rbuf, sizeof(rbuf), &rlen), "Slot 9 readable");
    TEST_ASSERT_EQ_INT(0, memcmp(exp, rbuf, sizeof(exp)), "Slot 9 data matches");

    disk_close(&df2);
    cleanup_temp_file(path);
}

static void test_080_integration_append_after_reload_from_disk(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "080");
    cleanup_temp_file(path);

    uint8_t page[PAGE_SIZE];
    page_init(page);
    uint8_t r0[64], r1[64], r2[90];
    fill_deterministic_payload(r0, 64, 8001);
    fill_deterministic_payload(r1, 64, 8002);
    fill_deterministic_payload(r2, 90, 8003);
    uint16_t s0 = 0, s1 = 0, s2 = 0;

    page_write_record(page, r0, 64, &s0);
    page_write_record(page, r1, 64, &s1);
    page_delete_record(page, s0);

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 0), "Write initial page");
    disk_close(&df);

    DiskFile df2 = disk_open(path);
    uint8_t reloaded[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df2, reloaded, 0), "Reload page");
    TEST_ASSERT_EQ_INT(0, page_write_record(reloaded, r2, 90, &s2), "Insert 90B record after reload");
    TEST_ASSERT_EQ_UINT(2, s2, "New slot 2 allocated because slot 0 only held 64B");
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df2, reloaded, 0), "Flush modified page");
    disk_close(&df2);

    DiskFile df3 = disk_open(path);
    uint8_t final_page[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df3, final_page, 0), "Reload final page");

    uint8_t rbuf[128];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(-ENOENT, page_get_record(final_page, s0, rbuf, sizeof(rbuf), &rlen), "Slot 0 still deleted");
    TEST_ASSERT_EQ_INT(0, page_get_record(final_page, s1, rbuf, sizeof(rbuf), &rlen), "Slot 1 intact");
    TEST_ASSERT_EQ_INT(0, memcmp(r1, rbuf, 64), "Slot 1 data matches");
    TEST_ASSERT_EQ_INT(0, page_get_record(final_page, s2, rbuf, sizeof(rbuf), &rlen), "Slot 2 intact");
    TEST_ASSERT_EQ_INT(0, memcmp(r2, rbuf, 90), "Slot 2 data matches");

    disk_close(&df3);
    cleanup_temp_file(path);
}

static void test_081_integration_auto_compaction_persists_cleanly(void) {
    char path[256];
    make_temp_db_path(path, sizeof(path), "081");
    cleanup_temp_file(path);

    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t blk[800];
    uint16_t s[4];
    for (int i = 0; i < 4; i++) {
        fill_deterministic_payload(blk, 800, (uint32_t)(810 + i));
        TEST_ASSERT_EQ_INT(0, page_write_record(page, blk, 800, &s[i]), "Write 800B block");
    }
    page_delete_record(page, s[0]);
    page_delete_record(page, s[2]);

    uint8_t big[1500];
    fill_deterministic_payload(big, 1500, 8199);
    uint16_t s_big = 0;
    TEST_ASSERT_EQ_INT(0, page_write_record(page, big, 1500, &s_big), "Trigger auto-compaction");
    TEST_ASSERT_EQ_UINT(s[0], s_big, "Reused slot 0");

    DiskFile df = disk_open(path);
    TEST_ASSERT_EQ_INT(0, disk_write_page(&df, page, 0), "Persist compacted page");
    disk_close(&df);

    DiskFile df2 = disk_open(path);
    uint8_t loaded[PAGE_SIZE];
    TEST_ASSERT_EQ_INT(0, disk_read_page(&df2, loaded, 0), "Reload compacted page");

    uint8_t rbuf[1600];
    uint16_t rlen = 0;
    TEST_ASSERT_EQ_INT(0, page_get_record(loaded, s_big, rbuf, sizeof(rbuf), &rlen), "Read big record");
    TEST_ASSERT_EQ_UINT(1500, rlen, "Length is 1500");
    TEST_ASSERT_EQ_INT(0, memcmp(big, rbuf, 1500), "Big record matches");

    fill_deterministic_payload(blk, 800, 811);
    TEST_ASSERT_EQ_INT(0, page_get_record(loaded, s[1], rbuf, sizeof(rbuf), &rlen), "Read slot 1");
    TEST_ASSERT_EQ_INT(0, memcmp(blk, rbuf, 800), "Slot 1 matches");

    fill_deterministic_payload(blk, 800, 813);
    TEST_ASSERT_EQ_INT(0, page_get_record(loaded, s[3], rbuf, sizeof(rbuf), &rlen), "Read slot 3");
    TEST_ASSERT_EQ_INT(0, memcmp(blk, rbuf, 800), "Slot 3 matches");

    disk_close(&df2);
    cleanup_temp_file(path);
}

static void test_082_reverse_delete_and_refill_lifecycle(void) {
    uint8_t page[PAGE_SIZE];
    page_init(page);

    uint8_t rec[100];
    uint16_t sids[20];
    for (int i = 0; i < 20; i++) {
        fill_deterministic_payload(rec, 100, (uint32_t)(8200 + i));
        TEST_ASSERT_EQ_INT(0, page_write_record(page, rec, 100, &sids[i]), "Initial insert");
    }

    for (int i = 19; i >= 0; i--) {
        TEST_ASSERT_EQ_INT(0, page_delete_record(page, sids[i]), "Reverse delete");
    }

    for (int i = 0; i < 20; i++) {
        fill_deterministic_payload(rec, 100, (uint32_t)(9200 + i));
        uint16_t new_sid = 999;
        TEST_ASSERT_EQ_INT(0, page_write_record(page, rec, 100, &new_sid), "Refill deleted slot");
        TEST_ASSERT_EQ_UINT((uint16_t)i, new_sid, "Reused slot_id in ascending order");
    }

    PageHeader *hdr = (PageHeader *)page;
    TEST_ASSERT_EQ_UINT(20, hdr->slot_count, "slot_count stayed 20 without growing");

    for (int i = 0; i < 20; i++) {
        uint8_t rbuf[100];
        uint16_t rlen = 0;
        fill_deterministic_payload(rec, 100, (uint32_t)(9200 + i));
        TEST_ASSERT_EQ_INT(0, page_get_record(page, (uint16_t)i, rbuf, sizeof(rbuf), &rlen), "Read refilled record");
        TEST_ASSERT_EQ_UINT(100, rlen, "Length is 100");
        TEST_ASSERT_EQ_INT(0, memcmp(rec, rbuf, 100), "Data matches");
    }
}

static void test_083_repeated_churn_insert_delete_100_cycles_on_single_page(void) {
    uint8_t page[PAGE_SIZE], rd[256];
    page_init(page);

    uint16_t cur_slot[32];
    uint8_t expected[32][100];
    uint16_t exp_len[32] = {0};

    for (int i = 0; i < 32; i++) {
        exp_len[i] = (uint16_t)(40 + (i % 40));
        fill_deterministic_payload(expected[i], exp_len[i], (uint32_t)i);
        TEST_ASSERT_EQ_INT(0, page_write_record(page, expected[i], exp_len[i], &cur_slot[i]), "Initial populate");
    }

    for (int cycle = 0; cycle < 100; cycle++) {
        int victim = (cycle * 7) % 32;
        TEST_ASSERT_EQ_INT(0, page_delete_record(page, cur_slot[victim]), "Churn delete");

        uint16_t new_len = (uint16_t)(30 + (cycle % 50));
        fill_deterministic_payload(expected[victim], new_len, (uint32_t)(1000 + cycle));
        exp_len[victim] = new_len;
        TEST_ASSERT_EQ_INT(0, page_write_record(page, expected[victim], new_len, &cur_slot[victim]), "Churn re-insert");
    }

    for (int i = 0; i < 32; i++) {
        uint16_t len = 0;
        TEST_ASSERT_EQ_INT(0, page_get_record(page, cur_slot[i], rd, sizeof(rd), &len), "Verify after churn");
        TEST_ASSERT_EQ_UINT(exp_len[i], len, "Length matches after churn");
        TEST_ASSERT_EQ_INT(0, memcmp(expected[i], rd, exp_len[i]), "Data matches after churn");
    }
}

/* ============================================================================
 * Main Test Runner
 * ============================================================================ */

int main(void) {
    printf("=== Running Storage Engine & Disk Manager Test Suite ===\n");

    /* Group A: DiskManager */
    RUN_TEST(test_001_disk_open_null_path_returns_invalid);
    RUN_TEST(test_002_disk_open_empty_path_returns_invalid);
    RUN_TEST(test_003_disk_open_creates_new_empty_file);
    RUN_TEST(test_004_disk_open_existing_file_preserves_size);
    RUN_TEST(test_005_disk_open_nonexistent_directory_fails);
    RUN_TEST(test_006_disk_close_null_pointer_returns_einval);
    RUN_TEST(test_007_disk_close_unopened_struct_returns_einval);
    RUN_TEST(test_008_disk_close_double_close_returns_einval);
    RUN_TEST(test_009_disk_write_page_null_df_returns_einval);
    RUN_TEST(test_010_disk_write_page_null_buf_returns_einval);
    RUN_TEST(test_011_disk_write_page_closed_df_returns_ebadf);
    RUN_TEST(test_012_disk_write_page_0_updates_size_and_count);
    RUN_TEST(test_013_disk_write_and_read_sequential_pages);
    RUN_TEST(test_014_disk_write_sparse_page_extends_file_size);
    RUN_TEST(test_015_disk_overwrite_existing_page_does_not_grow_file);
    RUN_TEST(test_016_disk_read_page_null_df_returns_einval);
    RUN_TEST(test_017_disk_read_page_null_buf_returns_einval);
    RUN_TEST(test_018_disk_read_page_closed_df_returns_ebadf);
    RUN_TEST(test_019_disk_read_page_beyond_eof_returns_enoent);
    RUN_TEST(test_020_disk_read_partial_trailing_page_returns_enoent);
    RUN_TEST(test_021_disk_get_page_count_closed_file_returns_zero);
    RUN_TEST(test_022_disk_page_id_overflow_protection);
    RUN_TEST(test_023_disk_write_and_read_reverse_order);
    RUN_TEST(test_024_disk_persistence_across_multiple_open_close_cycles);
    RUN_TEST(test_025_disk_write_all_zero_and_all_ff_pages);
    RUN_TEST(test_026_disk_write_50_pages_stress);
    RUN_TEST(test_027_disk_interleaved_read_write_same_page);
    RUN_TEST(test_028_disk_read_does_not_modify_file_size);
    RUN_TEST(test_029_disk_write_with_unaligned_heap_buffer);
    RUN_TEST(test_030_disk_external_fd_close_surfaces_error);

    /* Group B: Slotted Page Init & Lifecycle */
    RUN_TEST(test_031_page_init_null_returns_einval);
    RUN_TEST(test_032_page_init_sets_header_defaults);
    RUN_TEST(test_033_page_init_zeroes_entire_buffer);
    RUN_TEST(test_034_page_free_null_returns_einval);
    RUN_TEST(test_035_page_free_heap_allocated_page);
    RUN_TEST(test_036_struct_sizes_match_spec);
    RUN_TEST(test_037_reinit_used_page_resets_state);

    /* Group C: Record Write & Read */
    RUN_TEST(test_038_write_record_null_args_return_einval);
    RUN_TEST(test_039_write_record_zero_length_returns_emsgsize);
    RUN_TEST(test_040_write_record_exceeding_max_payload_returns_emsgsize);
    RUN_TEST(test_041_write_single_byte_record_and_read_back);
    RUN_TEST(test_042_write_max_payload_size_record_fills_exact_page);
    RUN_TEST(test_043_write_multiple_variable_length_records);
    RUN_TEST(test_044_fill_page_with_small_records_until_enospc);
    RUN_TEST(test_045_exact_boundary_when_payload_fits_but_slot_does_not);
    RUN_TEST(test_046_get_record_null_args_return_einval);
    RUN_TEST(test_047_get_record_invalid_slot_id_returns_enoent);
    RUN_TEST(test_048_get_record_small_buffer_returns_enobufs);
    RUN_TEST(test_049_get_record_zero_cap_returns_enobufs);
    RUN_TEST(test_050_write_binary_payload_with_embedded_nulls);

    /* Group D: Deletion & Slot Reuse */
    RUN_TEST(test_051_delete_record_null_page_returns_einval);
    RUN_TEST(test_052_delete_record_invalid_slot_returns_enoent);
    RUN_TEST(test_053_delete_record_marks_tombstone_and_blocks_get);
    RUN_TEST(test_054_double_delete_returns_enoent);
    RUN_TEST(test_055_delete_middle_record_preserves_neighbors);
    RUN_TEST(test_056_reuse_deleted_slot_with_equal_size_record);
    RUN_TEST(test_057_reuse_deleted_slot_with_smaller_record);
    RUN_TEST(test_058_larger_record_skips_too_small_deleted_slot_and_allocates_new_slot);
    RUN_TEST(test_059_first_fit_selects_earliest_fitting_deleted_slot);
    RUN_TEST(test_060_inplace_reusable_slot_preferred_over_compacted_slot);
    RUN_TEST(test_061_shrink_then_grow_same_slot_triggers_compaction);
    RUN_TEST(test_062_full_page_with_deleted_slot_returns_enospc_when_not_enough_bytes);

    /* Group E: Compaction & Auto-Defragmentation */
    RUN_TEST(test_063_page_compact_null_returns_einval);
    RUN_TEST(test_064_page_compact_empty_page_is_noop);
    RUN_TEST(test_065_page_compact_all_deleted_reclaims_all_payload_space);
    RUN_TEST(test_066_page_compact_preserves_slot_ids_of_live_records);
    RUN_TEST(test_067_auto_compaction_triggered_by_fragmented_writes);
    RUN_TEST(test_068_reuse_compacted_zero_offset_slot_on_subsequent_write);
    RUN_TEST(test_069_repeated_compaction_is_idempotent);

    /* Group F: Corruption & Bounds Validation */
    RUN_TEST(test_070_corrupted_header_free_space_ptr_above_page_size);
    RUN_TEST(test_071_corrupted_header_free_space_ptr_below_slot_array);
    RUN_TEST(test_072_corrupted_slot_offset_out_of_bounds_on_get);
    RUN_TEST(test_073_corrupted_slot_offset_below_free_space_ptr_on_get);
    RUN_TEST(test_074_corrupted_slot_on_delete_returns_eio);
    RUN_TEST(test_075_corrupted_deleted_slot_on_reuse_returns_eio);
    RUN_TEST(test_076_corrupted_slot_count_overflow_on_compact_returns_eio);
    RUN_TEST(test_077_corrupted_live_slot_bounds_on_compact_returns_eio);

    /* Group G: Integration & Stress */
    RUN_TEST(test_078_integration_write_slotted_page_to_disk_and_reload);
    RUN_TEST(test_079_integration_multi_page_database_crud);
    RUN_TEST(test_080_integration_append_after_reload_from_disk);
    RUN_TEST(test_081_integration_auto_compaction_persists_cleanly);
    RUN_TEST(test_082_reverse_delete_and_refill_lifecycle);
    RUN_TEST(test_083_repeated_churn_insert_delete_100_cycles_on_single_page);

    printf("\n=== Summary: %d/%d passed, %d failed ===\n",
           g_passed_tests, g_total_tests, g_failed_tests);

    return (g_failed_tests == 0) ? 0 : 1;
}
