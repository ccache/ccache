SUITE_fileclone_PROBE() {
    touch file1
    if $HOST_OS_APPLE; then
        # cp -c silently falls back to copying, so call clonefile(2) directly.
        if ! command -v python3 >/dev/null; then
            echo "python3 is not available"
        elif ! python3 -c '
import ctypes
import sys

sys.exit(ctypes.CDLL(None).clonefile(b"file1", b"file2", 0) != 0)
' >/dev/null 2>&1; then
            echo "file system doesn't support file cloning"
        fi
    elif ! cp --reflink=always file1 file2 >/dev/null 2>&1; then
        echo "file system doesn't support file cloning"
    fi
}

SUITE_fileclone() {
    # -------------------------------------------------------------------------
    TEST "Base case"

    generate_code 1 test.c

    $COMPILER -c -o reference_test.o test.c

    CCACHE_FILECLONE=1 $CCACHE_COMPILE -c test.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 2
    expect_equal_object_files reference_test.o test.o

    # Note: CCACHE_DEBUG=1 below is needed for the test case.
    CCACHE_FILECLONE=1 CCACHE_DEBUG=1 $CCACHE_COMPILE -c test.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 2
    expect_equal_object_files reference_test.o test.o
    if ! grep -q 'Cloning.*to test.o' test.o.*.ccache-log; then
        test_failed "Did not try to clone file"
    fi
    if grep -q 'Failed to clone' test.o.*.ccache-log; then
        test_failed "Failed to clone"
    fi

    # -------------------------------------------------------------------------
    TEST "Recache to existing raw file"

    generate_code 1 test.c

    CCACHE_FILECLONE=1 $CCACHE_COMPILE -c test.c
    expect_stat cache_miss 1
    expect_stat files_in_cache 2

    # Note: CCACHE_DEBUG=1 below is needed for the test case.
    CCACHE_FILECLONE=1 CCACHE_RECACHE=1 CCACHE_DEBUG=1 $CCACHE_COMPILE -c test.c
    expect_stat recache 1
    expect_stat files_in_cache 2
    if ! grep -q 'Cloning test.o to' test.o.*.ccache-log; then
        test_failed "Did not try to clone file"
    fi
    if grep -q 'Failed to clone' test.o.*.ccache-log; then
        test_failed "Failed to clone"
    fi

    # -------------------------------------------------------------------------
    TEST "Cloning not used for stored non-raw result"

    generate_code 1 test.c

    $COMPILER -c -o reference_test.o test.c

    $CCACHE_COMPILE -c test.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test.o test.o

    # Note: CCACHE_DEBUG=1 below is needed for the test case.
    CCACHE_FILECLONE=1 CCACHE_DEBUG=1 $CCACHE_COMPILE -c test.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test.o test.o
    if grep -q 'Cloning' test.o.*.ccache-log; then
        test_failed "Tried to clone"
    fi

    # -------------------------------------------------------------------------
    TEST "Split DWARF .dwo file is cloned"

    # Skip if -gsplit-dwarf not supported.
    touch test.c
    if ! $COMPILER -c -gsplit-dwarf test.c 2>/dev/null || [ ! -e test.dwo ]; then
        return
    fi

    generate_code 1 test.c

    $COMPILER -c -gsplit-dwarf -o reference_test.o test.c

    CCACHE_FILECLONE=1 $CCACHE_COMPILE -c -gsplit-dwarf test.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 3
    expect_equal_object_files reference_test.o test.o

    # Note: CCACHE_DEBUG=1 below is needed for the test case.
    CCACHE_FILECLONE=1 CCACHE_DEBUG=1 $CCACHE_COMPILE -c -gsplit-dwarf test.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 3
    expect_equal_object_files reference_test.o test.o
    if ! grep -q 'Cloning.*to test.o' test.o.*.ccache-log; then
        test_failed "Did not try to clone .o file"
    fi
    if ! grep -q 'Cloning.*to test.dwo' test.o.*.ccache-log; then
        test_failed "Did not try to clone .dwo file"
    fi
    if grep -q 'Failed to clone' test.o.*.ccache-log; then
        test_failed "Failed to clone"
    fi
}
