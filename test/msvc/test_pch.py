import shutil

import pytest

from conftest import CcacheTest


def test_clang_cl_pch_with_argument_terminator(ccache_exe):
    compiler = shutil.which("clang-cl")
    if not compiler:
        pytest.skip("clang-cl not found in PATH")

    with CcacheTest(ccache_exe) as test:
        test.env["CCACHE_SLOPPINESS"] = "pch_defines,time_macros"
        (test.workdir / "test.h").write_text("int x;\n")
        (test.workdir / "test.cpp").write_text('#include "test.h"\n')
        command = [
            ccache_exe,
            compiler,
            "/c",
            "/Yctest.h",
            "/Fptest.pch",
            "--",
            "test.cpp",
        ]

        test.run(command)
        assert test.stats()["miss"] == 1
        assert test.stats()["total_hit"] == 0
        for name in ["test.obj", "test.pch"]:
            (test.workdir / name).unlink()

        test.run(command)
        assert test.stats()["miss"] == 1
        assert test.stats()["total_hit"] == 1
        assert (test.workdir / "test.obj").exists()
        assert (test.workdir / "test.pch").exists()


# The preprocessed output has no #define lines, but the PCH keeps them.
# macros.pch is a header that is only named like a PCH.
@pytest.mark.parametrize("direct_mode", [True, False])
@pytest.mark.parametrize("define_in", ["pch.cpp", "pch.h", "macros.pch"])
def test_pch_define_change_is_miss(ccache_test, direct_mode, define_in):
    if not direct_mode:
        ccache_test.env["CCACHE_NODIRECT"] = "1"

    hit_kind = "direct_hit" if direct_mode else "preprocessed_hit"
    for value, hits in [(1, 0), (2, 0), (1, 1)]:
        files = {
            "pch.cpp": '#include "pch.h"\n',
            "pch.h": '#include "macros.pch"\n',
            "macros.pch": "",
            "use.cpp": (
                f'#include "pch.h"\nstatic_assert(VALUE == {value}, "stale PCH");\n'
            ),
        }
        files[define_in] = f"#define VALUE {value}\n" + files[define_in]
        for name, content in files.items():
            (ccache_test.workdir / name).write_text(content)

        ccache_test.compile(["/c", "/Ycpch.h", "/Fppch.pch", "pch.cpp"])
        stats = ccache_test.stats()
        assert stats["total_hit"] == hits
        assert stats[hit_kind] == hits

        result = ccache_test.run(
            ["cl", "/c", "/Yupch.h", "/Fppch.pch", "use.cpp"], check=False
        )
        assert result.returncode == 0, result.stdout


# With /Yc, /Fp names the output. A build system's clean step may keep the old
# .pch, which must not change the key.
@pytest.mark.parametrize("depend_mode", [False, True])
def test_pch_left_from_earlier_compile_is_direct_hit(ccache_test, depend_mode):
    if depend_mode:
        ccache_test.env["CCACHE_DEPEND"] = "1"
    (ccache_test.workdir / "pch.h").write_text("int x;\n")
    (ccache_test.workdir / "pch.cpp").write_text('#include "pch.h"\n')
    # Absolute, as CMake passes it. ccache records whether a relative path
    # exists only for the -Fp spelling, so a relative /Fp would hit either way.
    pch = ccache_test.workdir / "pch.pch"
    command = ["/c", "/Ycpch.h", f"/Fp{pch}", "pch.cpp"]

    ccache_test.compile(command)
    assert ccache_test.stats()["miss"] == 1
    (ccache_test.workdir / "pch.obj").unlink()

    ccache_test.compile(command)
    assert ccache_test.stats()["direct_hit"] == 1
    assert ccache_test.stats()["miss"] == 1
