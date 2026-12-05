"""PlatformIO pre-build script: provide FW_VERSION from `git describe --always --dirty`.

Writes $BUILD_DIR/generated/fw_version.h (only when the version changed, so unchanged
builds stay incremental) and adds that directory to the include path. A -D flag would
instead change the build flags of every file, including the framework, on each commit.
"""

import subprocess
from pathlib import Path

Import("env")  # noqa: F821 - provided by PlatformIO/SCons


def git_describe(project_dir):
    try:
        result = subprocess.run(
            ["git", "describe", "--always", "--dirty"],
            cwd=project_dir, capture_output=True, text=True, check=True,
        )
    except (OSError, subprocess.CalledProcessError):
        return "unknown"
    return result.stdout.strip() or "unknown"


def write_if_changed(path, text):
    if path.exists() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


version = git_describe(env.subst("$PROJECT_DIR"))  # noqa: F821
header_dir = Path(env.subst("$BUILD_DIR")) / "generated"  # noqa: F821
write_if_changed(
    header_dir / "fw_version.h",
    f'#pragma once\n#define FW_VERSION "{version}"\n',
)
env.Append(CPPPATH=[str(header_dir)])  # noqa: F821
print(f"FW_VERSION = {version}")
