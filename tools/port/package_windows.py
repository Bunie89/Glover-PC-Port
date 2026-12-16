"""Build and smoke-test the Windows ZIP from an explicit file list."""

import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[2]


def main(exe, sdk):
    output = exe.parent / "Glover-PC-Port-Windows-x64.zip"
    with tempfile.TemporaryDirectory(dir=exe.parent) as tmp:
        archive = Path(tmp) / output.name
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as package:
            package.write(exe, "glover.exe")
            package.write(sdk / "bin/SDL3.dll", "SDL3.dll")
            package.write(sdk / "share/licenses/SDL3/LICENSE.txt", "SDL3-LICENSE.txt")
            package.write(ROOT / "LICENSE", "LICENSE.txt")
            package.write(ROOT / "port/windows/README.txt", "README.txt")
            launcher = (ROOT / "port/windows/Play.cmd").read_text(encoding="ascii")
            package.writestr("Play.cmd", launcher.replace("\n", "\r\n"))

        # Test the extracted distribution, not the build directory. In
        # particular, MinGW's bin directory must not satisfy missing DLLs.
        test = Path(tmp) / "Test install"
        with zipfile.ZipFile(archive) as package:
            package.extractall(test)
        windows = Path(os.environ["SystemRoot"])
        env = dict(os.environ, PATH=f"{windows / 'System32'};{windows}")
        subprocess.run([test / "glover.exe", "--print-paths"], cwd=test,
                       env=env, check=True, stdout=subprocess.DEVNULL, timeout=30)
        archive.replace(output)
    print(f"{hashlib.sha256(output.read_bytes()).hexdigest()}  {output.name}")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
