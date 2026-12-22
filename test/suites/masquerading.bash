SUITE_masquerading_PROBE() {
    local compiler_binary
    if $HOST_OS_WINDOWS || $HOST_OS_CYGWIN; then
        echo "symlinks not supported on $(uname -s)"
        return
    fi
    if [ "$(dirname $COMPILER_BIN)" != . ]; then
        echo "compiler ($COMPILER_BIN) not taken from PATH"
        return
    fi
}

SUITE_masquerading_SETUP() {
    generate_code 1 test1.c
}

SUITE_masquerading() {
if ! $HOST_OS_WINDOWS && ! $HOST_OS_CYGWIN; then
    # -------------------------------------------------------------------------
    TEST "Masquerading via symlink, relative path"

    ln -s "$CCACHE" $COMPILER_BIN
    $COMPILER -c -o reference_test1.o test1.c

    PATH="${PWD}:${PATH}" ./$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    PATH="${PWD}:${PATH}" ./$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    # -------------------------------------------------------------------------
    TEST "Masquerading via symlink, absolute path"

    ln -s "$CCACHE" $COMPILER_BIN
    $COMPILER -c -o reference_test1.o test1.c

    PATH="${PWD}:${PATH}" $PWD/$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    PATH="${PWD}:${PATH}" $PWD/$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    # -------------------------------------------------------------------------
    TEST "Masquerading via symlink, ccache as launcher"

    ln -s "$CCACHE" $COMPILER_BIN
    $COMPILER -c -o reference_test1.o test1.c

    PATH="${PWD}:${PATH}" $CCACHE $PWD/$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    PATH="${PWD}:${PATH}" $CCACHE $PWD/$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    # -------------------------------------------------------------------------
    # Executable identity is available via dyld on macOS or /proc/self/exe.
    if [ "$(uname -s)" = Darwin ] || [ -e /proc/self/exe ]; then
        TEST "Masquerading via hard links, ccache as launcher"

        # The original executable may be on another filesystem or owned by
        # another user.
        cp "$CCACHE" ccache
        mkdir alias
        ln ccache "$COMPILER_BIN"
        ln ccache "alias/$COMPILER_BIN"
        $COMPILER -c -o reference_test1.o test1.c

        PATH="${PWD}/alias:${PATH}" \
            ./ccache "$PWD/$COMPILER_BIN" $COMPILER_ARGS -c test1.c
        expect_content_pattern "$CCACHE_LOGFILE" "!*Compiler: */alias/$COMPILER_BIN"*
        expect_stat preprocessed_cache_hit 0
        expect_stat cache_miss 1
        expect_stat files_in_cache 1
        expect_equal_object_files reference_test1.o test1.o

        PATH="${PWD}/alias:${PATH}" \
            ./ccache "$PWD/$COMPILER_BIN" $COMPILER_ARGS -c test1.c
        expect_stat preprocessed_cache_hit 1
        expect_stat cache_miss 1
        expect_stat files_in_cache 1
        expect_equal_object_files reference_test1.o test1.o
    fi

    local compiler_check
    for compiler_check in mtime content; do
        # ---------------------------------------------------------------------
        TEST "Masquerading via symlink, ccache as launcher, $compiler_check check"

        export CCACHE_COMPILERCHECK=$compiler_check
        mkdir wrapper
        printf '#!/bin/sh\nexec %s %s "$@"\n' \
            "$REAL_COMPILER_BIN" "$COMPILER_ARGS" >"wrapper/$COMPILER_BIN"
        chmod +x "wrapper/$COMPILER_BIN"
        ln -s "$CCACHE" "$COMPILER_BIN"

        PATH="${PWD}/wrapper:${PATH}" \
            $CCACHE "$PWD/$COMPILER_BIN" -c test1.c
        expect_stat preprocessed_cache_hit 0
        expect_stat cache_miss 1

        # Change the wrapper's content and size while keeping its output.
        printf '# Updated compiler wrapper\n' >>"wrapper/$COMPILER_BIN"
        PATH="${PWD}/wrapper:${PATH}" \
            $CCACHE "$PWD/$COMPILER_BIN" -c test1.c
        expect_stat preprocessed_cache_hit 0
        expect_stat cache_miss 2
    done
fi

    # -------------------------------------------------------------------------
    TEST "Masquerading via copy or hard link"

    cp "$CCACHE" $COMPILER_BIN
    $COMPILER -c -o reference_test1.o test1.c

    PATH="${PWD}:${PATH}" ./$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o

    PATH="${PWD}:${PATH}" ./$COMPILER_BIN $COMPILER_ARGS -c test1.c
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    expect_equal_object_files reference_test1.o test1.o
}
