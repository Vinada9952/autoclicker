import argparse
import subprocess
import sys
from pathlib import Path


ROOT_DIR = Path(__file__).resolve().parent.parent
BUILD_DIR = ROOT_DIR / "build"
DIST_DIR = ROOT_DIR / "dist"


def run_windows_batch(script_name):
    script = BUILD_DIR / script_name
    if not script.is_file():
        raise FileNotFoundError("Build script not found: {}".format(script))

    if sys.platform != "win32":
        raise RuntimeError("{} can only be run on Windows".format(script_name))

    print("Running {}...".format(script_name))
    subprocess.run(
        ["cmd.exe", "/d", "/c", str(script)],
        cwd=str(ROOT_DIR),
        check=True,
    )


def prepare_linux_source():
    source = ROOT_DIR / "autoclicker.cpp"
    output_dir = DIST_DIR / "cpp_linux_build"
    output = output_dir / "autoclicker.cpp"

    cpp_code = source.read_text(encoding="utf-8")
    cpp_code = cpp_code.replace("#include <windows.h>\n", "")
    output_dir.mkdir(parents=True, exist_ok=True)
    output.write_text(cpp_code, encoding="utf-8")
    print("Prepared Linux source: {}".format(output))


def parse_targets():
    parser = argparse.ArgumentParser(description="Build AutoClicker versions")
    parser.add_argument(
        "targets",
        nargs="*",
        choices=("python", "cpp", "linux", "all"),
        default=None,
        help="Build targets (default: all)",
    )
    return parser.parse_args()


def main():
    args = parse_targets()
    targets = set(args.targets or ["all"])
    if "all" in targets:
        targets = {"python", "cpp", "linux"}

    if "python" in targets:
        run_windows_batch("build_python.bat")

    if "cpp" in targets:
        run_windows_batch("build_cpp.bat")

    if "linux" in targets:
        prepare_linux_source()
        linux_script = BUILD_DIR / "build_linux.bat"
        if linux_script.stat().st_size:
            run_windows_batch("build_linux.bat")
        else:
            print(
                "Linux build script is not configured; source preparation is complete."
            )


if __name__ == "__main__":
    try:
        main()
    except (FileNotFoundError, RuntimeError, subprocess.CalledProcessError) as error:
        print("Build failed: {}".format(error), file=sys.stderr)
        sys.exit(1)