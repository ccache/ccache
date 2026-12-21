SUITE_bullseye_SETUP() {
    echo 'int value;' >test.c

    cat <<'EOF' >write-fragment.sh
#!/bin/sh
printf '%s\n' 'coverage data for test.c' >"$COVFILE"
exec "$@"
EOF
    chmod +x write-fragment.sh
}

# Windows needs a native executable to launch the mock covc shell script.
prepare_mock_covc() {
    if $HOST_OS_WINDOWS; then
        cat > mock-covc.c <<'EOF'
#include <process.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    const char **args = calloc(argc + 2, sizeof(*args));
    args[0] = "sh.exe";
    args[1] = "write-fragment.sh";
    for (int i = 1; i < argc; ++i) {
        args[i + 1] = argv[i];
    }
    return (int)_spawnvp(_P_WAIT, args[0], args);
}
EOF
        "$REAL_COMPILER_BIN" $COMPILER_ARGS mock-covc.c -o covc.exe
    else
        cp write-fragment.sh covc
    fi
}

SUITE_bullseye() {
    # -------------------------------------------------------------------------
    TEST "Reject an object-only result and restore the repaired fragment on a hit"

    unset CCACHE_NODIRECT
    prepare_mock_covc
    local old_path=$PATH
    export PATH="$PWD:$PATH"
    export COVFILE="$PWD/coverage.cov"
    local compile="$CCACHE_COMPILE -MD -MF test.d -c test.c -o test.o"
    CCACHE_BULLSEYE=0 $compile
    local plain_result=$(find_result_files "$CCACHE_DIR")

    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 2
    mv test.o.cov cold.cov
    mv test.o cold.o

    local bullseye_result=$(find_result_files "$CCACHE_DIR" | grep -Fxv "$plain_result")
    cp "$plain_result" "$bullseye_result"
    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 3
    expect_equal_content cold.cov test.o.cov
    rm test.o test.o.cov
    CCACHE_READONLY=1 CCACHE_BULLSEYE=1 $compile
    expect_stat direct_cache_hit 1
    expect_equal_object_files cold.o test.o
    expect_equal_content cold.cov test.o.cov
    export PATH="$old_path"

    # -------------------------------------------------------------------------
    TEST "Automatic fragments keep the caller's namespace and isolate plain objects"

    unset CCACHE_NODIRECT
    prepare_mock_covc
    local mock_covc=covc
    if $HOST_OS_WINDOWS; then
        mock_covc=covc.exe
    fi
    local old_path=$PATH
    export PATH="$PWD:$PATH"
    export COVFILE="$PWD/coverage.cov"
    local compile="$CCACHE_COMPILE -MD -MF test.d -c test.c -o test.o"
    CCACHE_BULLSEYE=0 $compile
    expect_stat cache_miss 1
    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 2
    expect_exists test.o.cov
    expect_missing coverage.cov
    mv test.o.cov first.cov
    rm test.o
    CCACHE_BULLSEYE=true $compile
    expect_stat direct_cache_hit 1
    expect_equal_content first.cov test.o.cov

    CCACHE_NAMESPACE=private CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 3
    CCACHE_BULLSEYE=1 $compile
    expect_stat direct_cache_hit 2
    COVCOPT=changed CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 4
    CCACHE_BULLSEYE=1 $CCACHE_COMPILE -MD -MF test.d -c test.c -o other.o
    expect_stat cache_miss 5
    expect_exists other.o.cov
    echo '# changed instrumenter' >>"$mock_covc"
    CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 6

    echo 'srcdir=$TEST_ROOT' >covc.cfg
    TEST_ROOT=first CCACHE_BULLSEYE=1 $compile
    TEST_ROOT=second CCACHE_BULLSEYE=1 $compile
    expect_stat cache_miss 8
    TEST_ROOT=second CCACHE_BULLSEYE=1 $compile
    expect_stat direct_cache_hit 3

    # -------------------------------------------------------------------------
    TEST "Automatic Bullseye honors exclusions and instruments cache bypasses"

    prepare_mock_covc
    export COVFILE="$PWD/coverage.cov"
    export CCACHE_BULLSEYE=1
    echo '-DBullseyeCoverageDisable=1 -c test.c -o excluded.o' >args.rsp
    $CCACHE_COMPILE @args.rsp
    expect_exists excluded.o
    expect_missing excluded.o.cov
    expect_missing coverage.cov
    $CCACHE_COMPILE -c test.c -o uncached.o
    expect_exists uncached.o.cov
    CCACHE_READONLY=1 $CCACHE_COMPILE -MD -MF test.d -c test.c -o miss.o
    expect_exists miss.o.cov
    expect_stat files_in_cache 0
    printf '%s\n' '#!/bin/sh' ': >"$COVFILE"' 'exec "$@"' >write-fragment.sh
    if ! $HOST_OS_WINDOWS; then
        cp write-fragment.sh covc
    fi
    if $CCACHE_COMPILE -MD -MF test.d -c test.c -o empty.o 2>stderr; then
        test_failed "Expected an empty Bullseye fragment to fail"
    fi
    grep -Fq 'Bullseye produced no coverage for' stderr || test_failed "Expected a missing coverage error"
    if CCACHE_READONLY=1 $CCACHE_COMPILE -MD -MF test.d -c test.c -o empty.o 2>stderr; then
        test_failed "Expected an empty Bullseye fragment on a read-only miss to fail"
    fi
    grep -Fq 'Bullseye produced no coverage for' stderr || test_failed "Expected a missing coverage error"
    printf '%s\n' '#!/bin/sh' 'exec "$@"' >write-fragment.sh
    if ! $HOST_OS_WINDOWS; then
        cp write-fragment.sh covc
    fi
    if $CCACHE_COMPILE -c test.c -o missing.o 2>stderr; then
        test_failed "Expected a missing Bullseye fragment on cache bypass to fail"
    fi
    grep -Fq 'Bullseye produced no coverage for' stderr || test_failed "Expected a missing coverage error"
    expect_stat files_in_cache 0
    unset COVFILE
    if $CCACHE_COMPILE -c test.c 2>/dev/null; then
        test_failed "Expected automatic mode without COVFILE to fail"
    fi
    unset CCACHE_BULLSEYE
    export PATH="$old_path"
}
