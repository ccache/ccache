nvcc_ldir_configure() {
    local nvcc_dir
    nvcc_dir=$(dirname "$REAL_NVCC")
    nvcc_ldir=$nvcc_dir/../nvvm/libdevice
    cicc_path=$nvcc_dir/../nvvm/bin
    nvcc_idir=$nvcc_dir/../include
    # Workaround for Canonical's Ubuntu package.
    [ ! -d "$nvcc_ldir" ] && nvcc_ldir=/usr/lib/nvidia-cuda-toolkit/libdevice
    [ ! -d "$cicc_path" ] && cicc_path=/usr/lib/nvidia-cuda-toolkit/bin
    [ ! -d "$nvcc_idir" ] && nvcc_idir=/usr/include

    nvcc_path=$PATH:$cicc_path
    nvcc_opts_cuda=(-Wno-deprecated-gpu-targets -c -ccbin "$COMPILER_BIN"
                    -I "$nvcc_idir" --dont-use-profile)
}

SUITE_nvcc_ldir_PROBE() {
    if [ -z "$REAL_NVCC" ]; then
        echo "nvcc is not available"
        return
    elif ! command -v cuobjdump >/dev/null; then
        echo "cuobjdump is not available"
        return
    fi

    nvcc_ldir_configure
    if [ ! -d "$nvcc_ldir" ]; then
        echo "libdevice directory $nvcc_ldir not found"
        return
    elif [ ! -d "$cicc_path" ]; then
        echo "path $cicc_path not found"
        return
    elif [ ! -d "$nvcc_idir" ]; then
        echo "include directory $nvcc_idir not found"
        return
    fi

    echo "int main() { return 0; }" > canary.cu
    if ! PATH=$nvcc_path "$REAL_NVCC" "${nvcc_opts_cuda[@]}" \
            --libdevice-directory "$nvcc_ldir" canary.cu >/dev/null 2>&1; then
        echo "nvcc cannot compile with host compiler $COMPILER_BIN and --dont-use-profile"
    fi
}

SUITE_nvcc_ldir_SETUP() {
    nvcc_SETUP
}

SUITE_nvcc_ldir() {
    nvcc_ldir_configure
    local cuobjdump="cuobjdump -all -elf -symbols -ptx -sass"
    local -a test_opts

    # ---------------------------------------------------------------------
    TEST "Option --libdevice-directory"

    local -x PATH=$nvcc_path
    test_opts=("${nvcc_opts_cuda[@]}" --libdevice-directory "$nvcc_ldir")

    "$REAL_NVCC" "${test_opts[@]}" -o reference_test1.o test_cuda.cu
    $cuobjdump reference_test1.o > reference_test1.dump

    # First compile.
    $CCACHE "$REAL_NVCC" "${test_opts[@]}" test_cuda.cu
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    $cuobjdump test_cuda.o > test1.dump
    expect_equal_content reference_test1.dump test1.dump

    $CCACHE "$REAL_NVCC" "${test_opts[@]}" test_cuda.cu
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    $cuobjdump test_cuda.o > test1.dump
    expect_equal_content reference_test1.dump test1.dump

    # ---------------------------------------------------------------------
    TEST "Option -ldir"

    test_opts=("${nvcc_opts_cuda[@]}" -ldir "$nvcc_ldir")
    "$REAL_NVCC" "${test_opts[@]}" -o reference_test1.o test_cuda.cu
    $cuobjdump reference_test1.o > reference_test1.dump

    # First compile.
    $CCACHE "$REAL_NVCC" "${test_opts[@]}" test_cuda.cu
    expect_stat preprocessed_cache_hit 0
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    $cuobjdump test_cuda.o > test1.dump
    expect_equal_content reference_test1.dump test1.dump

    $CCACHE "$REAL_NVCC" "${test_opts[@]}" test_cuda.cu
    expect_stat preprocessed_cache_hit 1
    expect_stat cache_miss 1
    expect_stat files_in_cache 1
    $cuobjdump test_cuda.o > test1.dump
    expect_equal_content reference_test1.dump test1.dump
}
