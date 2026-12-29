"""Check the core metadata and project-owned component generation modes."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time


BODY = """namespace demo {
AZURE_TYPE("test.body", 1)
struct Body {
 AZURE_FIELD("Speed", 0, 20)
 float speed = 5;
};
}
"""


def verify(executable, root):
    source, out = root / "components.hpp", root / "generated.hpp"

    def run(*extra):
        return subprocess.run([executable, out, source, *extra], capture_output=True, text=True)

    source.write_text(BODY, encoding="utf-8")
    result = run()
    assert result.returncode == 0, result.stderr
    first, stamp = out.read_bytes(), out.stat().st_mtime_ns
    time.sleep(0.02)
    assert run().returncode == 0 and out.stat().st_mtime_ns == stamp, "Unchanged generation rewrote the output"
    source.write_text(BODY.replace("float speed", "double speed"), encoding="utf-8")
    result = run()
    assert result.returncode != 0 and ":4:" in result.stderr, result.stderr
    assert out.read_bytes() == first, "Failed generation damaged the output"

    source.write_text(BODY.replace("AZURE_FIELD(", "AZURE_FIELD ("), encoding="utf-8")
    assert run().returncode == 0
    result = run("--installer", "installDemoComponents")
    assert result.returncode == 0, result.stderr
    generated = out.read_text(encoding="utf-8")
    assert "installDemoComponents(ComponentRegistry& registry)" in generated
    assert "registry.registerComponent<demo::Body>(" in generated
    assert "registerGeneratedTypes" not in generated
    for invalid in (("--installer", "bad-name"), ("--installer",),
                    ("--installer", "installDemo", "--components-output", root / "bindings.hpp")):
        assert run(*invalid).returncode != 0, invalid
        assert out.read_text(encoding="utf-8") == generated
    source.write_text(BODY + BODY.replace("struct Body", "struct Other"), encoding="utf-8")
    assert run().returncode != 0, "Duplicate stable type was accepted"
    assert run("--installer", "installDemoComponents").returncode != 0
    print("Incremental metadata, installer bindings and failed-output retention passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        verify(Path(sys.argv[1]).resolve(), Path(directory))
