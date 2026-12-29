import ctypes
import os
import subprocess
from codecs import BOM_UTF8

import pytest

# Exceed 8192 characters so ccache passes the arguments in a response file.
PADDING_DEFINES = [f"/DPADDING_DEFINE_{i}=1" for i in range(400)]


@pytest.fixture(scope="session")
def utf8_process(ccache_exe):
    # ccache's manifest can give it a different code page from Python. Probe
    # the encoding of an environment variable independently of compilation.
    value = "\u041a\u0d0a"
    result = subprocess.check_output(
        [ccache_exe, "--get-config", "namespace"],
        env=dict(os.environ, CCACHE_NAMESPACE=value),
    )
    return result.strip() == value.encode()


@pytest.mark.parametrize("option", [b"/Foa\xfc.obj", b"/Fo a\xfc.obj"])
def test_non_utf8_path(ccache_test, option, utf8_process):
    source = ccache_test.workdir / "test.c"
    source.write_text("int x;\n")
    response = ccache_test.workdir / "args.rsp"
    response.write_bytes(b"/c /nologo test.c " + option)

    # The original compiler must accept the response file without ccache.
    ccache_test.run(["cl", "@args.rsp"])
    objects = list(ccache_test.workdir.glob("*.obj"))
    assert len(objects) == 1
    output = objects[0]
    output.unlink()

    ccache_test.compile(["@args.rsp"])

    assert output.exists()
    stats = ccache_test.stats()
    assert stats["miss"] == (0 if utf8_process else 1)
    assert stats["total_hit"] == 0


@pytest.mark.parametrize(
    "encoding, output",
    [
        ("ascii", "output.obj"),
        ("utf-8-sig", "output.obj"),
        ("utf-16", "output.obj"),
        ("utf-8-sig", "out\u041a.obj"),
        ("utf-16", "out\u041a.obj"),  # 0x1a looks like EOF in text mode.
        ("utf-16", "out\u0d0a\u0d0a.obj"),  # 0x0d 0x0a looks like CRLF.
    ],
)
def test_response_file_encoding(ccache_test, encoding, output, utf8_process):
    (ccache_test.workdir / "test.c").write_text("int x;\n")
    (ccache_test.workdir / "args.rsp").write_text(
        f"/c /nologo /Fo{output} test.c", encoding=encoding
    )

    ccache_test.compile(["@args.rsp"])
    (ccache_test.workdir / output).unlink()
    ccache_test.compile(["@args.rsp"])

    assert (ccache_test.workdir / output).exists()
    stats = ccache_test.stats()
    expected = 1 if output.isascii() or utf8_process else 0
    assert stats["miss"] == expected
    assert stats["total_hit"] == expected


@pytest.mark.parametrize(
    "args, marker",
    [
        ('/DZ=1\x1a /DMSG=\\"b\\"', b"MARK[none]"),
        ('/DMSG=\\"b\\"\x1a', b"MARK[b]"),
    ],
)
def test_utf16_ctrl_z_ends_input(ccache_test, args, marker):
    data = f"/c /nologo test.c {args}".encode("utf-16")
    check_response_define(ccache_test, data, marker, 1)


@pytest.mark.parametrize("encoding", ["utf-8-sig", "utf-16"])
def test_doubled_bom(ccache_test, encoding):
    args = '\ufeff/DMSG=\\"b\\" /c /nologo test.c'
    check_response_define(ccache_test, args.encode(encoding), b"MARK[none]", 0)


@pytest.mark.parametrize("space", ["\v", "\f", "\u0085", "\u00a0", "\u2028", "\u3000"])
def test_extra_whitespace_bypasses_cache(ccache_test, space):
    args = f'/c /nologo test.c /DZ=1{space}/DMSG=\\"b\\"'
    check_response_define(ccache_test, args.encode("utf-8-sig"), b"MARK[b]", 0)


@pytest.mark.parametrize("encoding", ["ascii", "utf-8-sig", "utf-16"])
def test_response_file_embedded_nul(ccache_test, encoding):
    args = '/c /nologo test.c /DZ=1\0\n/DMSG=\\"b\\"\n'
    check_response_define(ccache_test, args.encode(encoding), b"MARK[b]", 0)


@pytest.mark.parametrize("encoding", ["ascii", "utf-8-sig", "utf-16"])
@pytest.mark.parametrize("newline", ["\n", "\r\n"], ids=["lf", "crlf"])
@pytest.mark.parametrize(
    "include, expected",
    [(r'/I"inc\"', 0), (r'/I"inc\\"', 1)],
    ids=["escaped-quote", "closed-quote"],
)
def test_response_file_quoted_newline(
    ccache_test, encoding, newline, include, expected
):
    # cl.exe starts a new argument on the next line even if the quote is open.
    args = f'/c /nologo test.c {include}{newline}/DMSG=\\"b\\"{newline}'
    check_response_define(ccache_test, args.encode(encoding), b"MARK[b]", expected)


def check_response_define(ccache_test, data, marker, expected):
    workdir = ccache_test.workdir
    (workdir / "test.c").write_text(
        '#ifndef MSG\n#define MSG "none"\n#endif\nchar msg[] = "MARK[" MSG "]";\n'
    )
    (workdir / "args.rsp").write_bytes(data)
    output = workdir / "test.obj"
    ccache_test.run(["cl", "@args.rsp"])
    assert marker in output.read_bytes()
    for _ in range(2):
        output.unlink()
        ccache_test.compile(["@args.rsp"])
        assert marker in output.read_bytes()

    stats = ccache_test.stats()
    assert stats["miss"] == expected
    assert stats["total_hit"] == expected


@pytest.mark.parametrize("disable", [False, True])
def test_long_command_line_with_non_ascii_path(ccache_test, disable, utf8_process):
    if not utf8_process:
        pytest.skip("Requires a UTF-8 process to pass the Unicode path on argv")
    if disable:
        ccache_test.env["CCACHE_DISABLE"] = "1"
    directory = ccache_test.workdir / "dir \u041a"
    directory.mkdir()
    (directory / "test.c").write_text("int x;\n")

    args = ["/c", "/nologo", *PADDING_DEFINES, str(directory / "test.c")]
    output = ccache_test.workdir / "test.obj"
    ccache_test.compile(args)
    assert output.exists()
    if not disable:
        original = output.read_bytes()
        output.unlink()
        ccache_test.compile(args)
        assert output.read_bytes() == original
        stats = ccache_test.stats()
        assert stats["miss"] == 1
        assert stats["total_hit"] == 1


@pytest.mark.parametrize("padding", [[], PADDING_DEFINES], ids=["short", "long"])
def test_ambiguous_ansi_response_file(ccache_test, padding, utf8_process):
    if ctypes.windll.kernel32.GetACP() != 1252:
        pytest.skip("Requires Windows code page 1252")

    # The same bytes name different include directories with and without a BOM.
    workdir = ccache_test.workdir
    for name, value in [("d\u00c3\u00bc", "ANSI"), ("fallback", "UTF8")]:
        directory = workdir / name
        directory.mkdir()
        (directory / "conf.h").write_text(f'#define HEADER "{value}"\n')
    (workdir / "test.c").write_text(
        '#include <conf.h>\nchar msg[] = "MARK[" MSG ":" HEADER "]";\n'
    )
    args = (
        b'/c /nologo test.c "/DMSG=\\"\xc3\xbc\\"" /Id\xc3\xbc /Ifallback '
        + " ".join(padding).encode()
    )
    (workdir / "ansi.rsp").write_bytes(args)
    (workdir / "utf8.rsp").write_bytes(BOM_UTF8 + args)
    output = workdir / "test.obj"

    # Try the other encoding before and after populating the same cache.
    for cacheable in [False, True, False]:
        marked = utf8_process if cacheable else not utf8_process
        response = "@utf8.rsp" if marked else "@ansi.rsp"
        marker = b"MARK[\xfc:UTF8]" if marked else b"MARK[\xc3\xbc:ANSI]"
        ccache_test.reset_stats()
        ccache_test.run(["cl", response])
        assert marker in output.read_bytes()
        for _ in range(2):
            output.unlink()
            ccache_test.compile([response])
            assert marker in output.read_bytes()

        stats = ccache_test.stats()
        expected = 1 if cacheable else 0
        assert stats["miss"] == expected
        assert stats["total_hit"] == expected


@pytest.mark.parametrize("padding", [[], PADDING_DEFINES], ids=["short", "long"])
@pytest.mark.parametrize(
    "bom, define, marker",
    [
        (b"", b'"/DMSG=\\"\xfc\\""', b"MARK[\xfc]"),
        (BOM_UTF8, b'"/DMSG=\\"\xfc\\""', b"MARK[?]"),
        (BOM_UTF8, b'"/DMSG=\\"\xc3\xbc\xfc\\""', b"MARK[\xfc?]"),
        # Removing the empty quotes joins two bytes into valid UTF-8.
        (b"", b'/DMSG=\\"\xc3""\xbc\\"', b"MARK[\xc3\xbc]"),
        (BOM_UTF8, b'/DMSG=\\"\xc3""\xbc\\"', b"MARK[??]"),
    ],
    ids=["ansi", "invalid-utf8", "mixed-utf8", "ansi-split", "utf8-split"],
)
def test_response_file_define(ccache_test, padding, bom, define, marker, utf8_process):
    if ctypes.windll.kernel32.GetACP() != 1252:
        pytest.skip("Requires Windows code page 1252")

    data = bom + b"/c /nologo test.c " + define + b" " + " ".join(padding).encode()
    expected = 1 if not bom and not utf8_process else 0
    check_response_define(ccache_test, data, marker, expected)
