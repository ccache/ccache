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
