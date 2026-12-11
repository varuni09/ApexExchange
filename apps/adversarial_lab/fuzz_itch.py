#!/usr/bin/env python3
"""Atheris (libFuzzer-based Python instrumentation) on the actual historical adapter."""
import pathlib, sys, tempfile
import atheris
with atheris.instrument_imports():
    sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'real_itch_bench'))
    from normalize import normalize
import contextlib, io
scratch=tempfile.TemporaryDirectory(); root=pathlib.Path(scratch.name); source=root/'input.itch'
def test(data):
    if len(data)>65536:return
    source.write_bytes(data)
    try:
        with contextlib.redirect_stdout(io.StringIO()):normalize(source,'APEX',root,8)
    except ValueError:pass # documented malformed input, including UnicodeDecodeError
    # Other errors (KeyError, IndexError, AssertionError, etc.) escape as crashes.
if __name__=='__main__':
    atheris.Setup(sys.argv,test);atheris.Fuzz()
