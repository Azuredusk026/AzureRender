"""Select independent GPU test groups and verify complete JUnit coverage."""
import hashlib
import json
import os
from pathlib import Path


MARKER = "AZURE_EDITOR_GPU_GROUPS "


def select(suite, executable, names, *, inputs=None):
    """Keep the complete run as the default. Scope a slice to one exact CTest."""
    groups = tuple(names)
    if not groups or len(set(groups)) != len(groups):
        raise ValueError("Expected distinct GPU test groups")
    setting = os.environ.get("AZURE_EDITOR_GPU_GROUPS")
    if setting is None:
        return groups
    name, _, keys = setting.partition("=")
    selected = keys.split(",")
    if not keys or name != suite or len(set(selected)) != len(selected) or not set(selected) <= set(groups):
        raise ValueError(f"Expected {suite}=<groups> from {groups}, got {setting!r}")
    record = dict(suite=suite, available=groups, selected=selected,
                  executableSha256=hashlib.sha256(Path(executable).read_bytes()).hexdigest())
    if inputs is not None:
        payload = json.dumps(inputs, sort_keys=True, separators=(",", ":")).encode("utf-8")
        record["inputsSha256"] = hashlib.sha256(payload).hexdigest()
    print(MARKER + json.dumps(record, separators=(",", ":")), flush=True)
    return tuple(key for key in groups if key in selected)


def verify(suite, cases):
    """Reject failed, repeated, unmatched or incomplete groups across JUnit testcases."""
    reference = None
    seen = set()
    for case in cases:
        if (case.get("name") != suite or case.get("status") != "run" or
                any(case.find(k) is not None for k in ("failure", "error", "skipped"))):
            raise ValueError(f"Expected a passing testcase for {suite}")
        lines = [line for line in case.findtext("system-out", "").splitlines() if line.startswith(MARKER)]
        if len(lines) != 1:
            raise ValueError(f"Expected one group manifest for {suite}")
        record = json.loads(lines[0][len(MARKER):])
        current = (record["available"], record["executableSha256"], record.get("inputsSha256"))
        if record["suite"] != suite or (reference and current != reference):
            raise ValueError(f"Different suites, groups, builds or inputs for {suite}")
        reference = current
        if not record["selected"]:
            raise ValueError(f"Empty {suite} group selection")
        for group in record["selected"]:
            if group in seen:
                raise ValueError(f"Repeated {suite} group {group}")
            seen.add(group)
    if not reference or not seen or seen != set(reference[0]):
        raise ValueError(f"Incomplete {suite} coverage {sorted(seen)}")
    return sorted(seen)


if __name__ == "__main__":
    from argparse import ArgumentParser
    from xml.etree import ElementTree

    parser = ArgumentParser(description=__doc__)
    parser.add_argument("suite")
    parser.add_argument("junit", type=Path, nargs="+")
    args = parser.parse_args()
    tests = [case for report in args.junit for case in ElementTree.parse(report).getroot().findall("testcase")]
    print(args.suite, "complete", *verify(args.suite, tests))
