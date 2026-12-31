"""Builds kyty_gpu.so, the renderer module, from the KytyPS5 fork (external/KytyPS5) with Clang.

Release build (Ninja, the fork's KYTY_BUILD_GPU_MODULE and KYTY_SYSTEM_FFMPEG options, x86-64-v3,
symbols kept so profiles name functions) into build/kyty/kyty_gpu.so. With a profile in
env-assets/pgo/kyty_gpu.profdata it is built with that profile (PGO) and ThinLTO.

Profile-guided optimization:
  1. --instrumented builds build/kyty-instrumented/kyty_gpu.so (KYTY_PGO_GENERATE);
     `serve --renderer instrumented` runs it and writes <session>/kyty-<pid>.profraw.
  2. --merge FILE... merges .profraw files into env-assets/pgo/kyty_gpu.profdata.
  3. A plain run rebuilds build/kyty with it. The build reads a copy named after the profile's
     contents (build/kyty/pgo-<hash>.profdata): the compile flags then change with the profile, so
     every object is rebuilt with it (the fork's rule: a new profile, a new file name).

A module built to be installed (build/kyty, --optimized) is checked by renderer_check.py; when the port cannot use it,
the build fails and the module that was there comes back.

Worktrees of the fork (agents' branches): --source <worktree> builds it into its own build dir
(default build/<worktree name>-build, plain release without PGO so two branches compare alike),
--target picks other targets (e.g. test programs). --sanitize thread builds a worktree with
ThreadSanitizer into build/<worktree name>-tsan-build (CP bench and test programs). --diagnostics
builds a worktree with the command processor's per-draw diagnostics compiled in
(KYTY_CP_DIAGNOSTICS, e.g. KYTY_CP_COMMIT_STATS=steps-instr) into build/<worktree name>-diag-build;
every other build leaves them out, as the product does. --optimized with --build-dir builds with PGO and
ThinLTO there, as build/kyty is built, to try a renderer without replacing the installed one. Every build holds
build/.build.lock, so builds from several agents run one at a time instead of exhausting this
machine's memory.

Second machine (--on ally, worktree and plain builds only): the source is synced to the Ally and
built there in a podman container with the same toolchain (tools/kyty-build.Containerfile, image
localhost/kyty-build:f45) with at most 6 jobs, holding the Ally's heavy-job lock (~/agents/.heavy.lock,
which game runs hold too): it refuses, saying why, while a game or another heavy job runs there; the built kyty_gpu.so (or each --target) is copied back into the local build
directory, with a --sanitize build's runtime (libclang_rt.*.so) beside it: the binaries' $ORIGIN
run path finds it there on the Ally, which has no Clang. Both machines run Fedora 45 (glibc 2.44), so the result runs on either.

A checkout with the FidelityFX SDK (FSR) gets that submodule checked out sparse (the folders the build
uses) when it is missing, and builds its shaders with the DXC release the SDK pins, which
tools/dxc.py installs under ~/dev on first use (official archive, checked sha256).

Needs clang, lld, llvm-profdata, ninja, cmake and the system FFmpeg development files
(Fedora: sudo dnf install clang lld llvm ninja-build cmake ffmpeg-free-devel).
"""

from __future__ import annotations

import argparse
import contextlib
import fcntl
import hashlib
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

import dxc
import renderer_check

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "external" / "KytyPS5"
BUILD = REPO / "build" / "kyty"
INSTRUMENTED = REPO / "build" / "kyty-instrumented"
PROFILE = REPO / "env-assets" / "pgo" / "kyty_gpu.profdata"
LOCK = REPO / "build" / ".build.lock"
SUBMODULES = ["SDL3", "magic_enum", "xxHash", "Vulkan-Headers", "SPIRV-Tools", "SPIRV-Headers",
              "VulkanMemoryAllocator", "fmt", "tracy", "spdlog", "LibAtrac9", "nlohmann_json", "imgui"]
# The FidelityFX SDK's folders the renderer builds from (its samples and media are left out).
SDK = "3rdparty/FidelityFX-SDK"
SDK_PATHS = ["Kits/FidelityFX/api", "Kits/FidelityFX/backend/vk", "Kits/FidelityFX/framegeneration",
             "Kits/FidelityFX/linux", "Kits/FidelityFX/upscalers"]
# Zen 2 and later (this PC's Zen 3, the Ally's Zen 4); upstream keeps it out of the codegen version.
MARCH = "x86-64-v3"


def check_tools(*tools: str) -> None:
    for tool in tools:
        if shutil.which(tool) is None:
            raise SystemExit(f"{tool} is missing (Fedora: sudo dnf install clang lld llvm ninja-build cmake pkgconf)")


@contextlib.contextmanager
def build_lock():
    LOCK.parent.mkdir(parents=True, exist_ok=True)
    with LOCK.open("w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print(f"waiting for {LOCK.relative_to(REPO)} (another build is running)", flush=True)
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def configure(source: Path, build: Path, options: list[str]) -> None:
    check_tools("clang", "clang++", "ninja", "cmake", "pkg-config")
    if subprocess.run(["pkg-config", "--exists", "libavcodec"]).returncode != 0:
        raise SystemExit("FFmpeg development files are missing (Fedora: sudo dnf install ffmpeg-free-devel)")
    missing = [name for name in SUBMODULES
               if not (source / "3rdparty" / name).is_dir() or not any((source / "3rdparty" / name).iterdir())]
    if missing:
        raise SystemExit(f"KytyPS5 submodules are missing: git -C {source} submodule update --init "
                         "--depth 1 " + " ".join(f"3rdparty/{name}" for name in missing))
    subprocess.run(configure_command(source, build, [*compilers(), *options]), check=True)


def compilers() -> list[str]:
    """Clang by its full path. A bare name that PATH resolves elsewhere than the build tree's cache (ccache's
    own `clang` links) makes CMake throw the cache away and configure again without the other options."""
    path = os.pathsep.join(folder for folder in os.environ["PATH"].split(os.pathsep) if "ccache" not in folder)
    return [f"-DCMAKE_{language}_COMPILER={shutil.which(name, path=path)}"
            for language, name in (("C", "clang"), ("CXX", "clang++"))]


def checkout_sdk(source: Path) -> None:
    """Checks out the fork's FidelityFX SDK submodule at its pinned commit, sparse (SDK_PATHS), when the
    fork has it; an existing checkout is moved to the pinned commit."""
    folder = source / SDK
    if f"path = {SDK}" not in ((source / ".gitmodules").read_text() if (source / ".gitmodules").is_file() else ""):
        return
    git = ["git", "-C", str(source)]
    commit = subprocess.run([*git, "ls-tree", "HEAD", SDK], check=True, capture_output=True,
                            text=True).stdout.split()[2]
    if folder.is_dir() and any(folder.iterdir()):
        checked_out = subprocess.run(["git", "-C", str(folder), "rev-parse", "HEAD"], check=True,
                                     capture_output=True, text=True).stdout.strip()
        if checked_out != commit:
            print(f"moving {SDK} from {checked_out[:12]} to {commit[:12]}", flush=True)
            subprocess.run(["git", "-C", str(folder), "fetch", "--quiet", "--filter=blob:none", "origin", commit],
                           check=True)
            subprocess.run(["git", "-C", str(folder), "checkout", "--quiet", commit], check=True)
        return
    url = subprocess.run([*git, "config", "-f", ".gitmodules", f"submodule.{SDK}.url"], check=True,
                         capture_output=True, text=True).stdout.strip()
    print(f"checking out {SDK} at {commit[:12]} (sparse)", flush=True)
    if folder.is_dir():
        folder.rmdir()
    subprocess.run(["git", "clone", "--filter=blob:none", "--no-checkout", url, str(folder)], check=True)
    subprocess.run(["git", "-C", str(folder), "sparse-checkout", "set", "--cone", *SDK_PATHS], check=True)
    subprocess.run(["git", "-C", str(folder), "checkout", "--quiet", commit], check=True)
    subprocess.run([*git, "submodule", "init", SDK], check=True)
    subprocess.run([*git, "submodule", "absorbgitdirs", SDK], check=True)


def configure_command(source: Path, build: Path, options: list[str]) -> list[str]:
    return ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
                    "-DKYTY_BUILD_GPU_MODULE=ON", "-DKYTY_SYSTEM_FFMPEG=ON", f"-DKYTY_MARCH={MARCH}",
                    "-DKYTY_BUILD_LAUNCHER=OFF", "-DKYTY_CP_DIAGNOSTICS=OFF",
                    "-DKYTY_BUILD_ORIGIN=Source", "-DBUILD_TESTING=OFF",
                    # SDL only inhibits the X11 screensaver with it; the game runs under Wayland or gamescope.
                    "-DSDL_X11_XSCRNSAVER=OFF", *options]


def build(source: Path, directory: Path, options: list[str], jobs: int, targets: list[str]) -> Path:
    with build_lock():
        checkout_sdk(source)
        pin = dxc.pinned(source)
        if pin is not None:
            options = [*options, f"-DFFX_DXC={dxc.install(pin)}"]
        configure(source, directory, options)
        subprocess.run(["cmake", "--build", str(directory), "--target", *targets, "--parallel", str(jobs)],
                       check=True)
    return directory / "kyty_gpu.so" if targets == ["kyty_gpu"] else directory


ALLY = "ally"
ALLY_IMAGE = "localhost/kyty-build:f45"
ALLY_BUILDS = "agents/astrobot/builds"
# Runs under bash on the Ally: $1 build root (relative to home), $2 command line inside the container,
# $3 the build tree's folder under the root (one per local build directory, as here).
# The build holds the heavy-job lock game runs take (measure.py), so a compile never overlaps a game
# run: both together exhausted the Ally's memory and froze it (2026-12-06 17:45, issue 0010).
ALLY_SCRIPT = r'''
set -eu
root=$HOME/$1
exec 9>"$HOME/agents/.heavy.lock"
if ! flock -n 9; then
  echo "the Ally's heavy-job lock is held (a game run or another heavy job); not building now:" >&2
  pgrep -af 'AstroBot|RunHybrid|podman run|cmake --build' | grep -v pgrep | cut -c1-160 >&2 || true
  exit 75
fi
if pgrep -f 'AstroBot-NonRT|RunHybrid/' > /dev/null; then
  echo "a game runs on the Ally outside the heavy-job lock; not building now:" >&2
  pgrep -af 'AstroBot-NonRT|RunHybrid/' | cut -c1-160 >&2
  exit 75
fi
mkdir -p "$root/$3" "$root/dxc"
podman run --rm --userns=keep-id -v "$root/src:/src:z" -v "$root/$3:/build:z" -v "$root/dxc:/dxc:z" -w /build \
  ''' + ALLY_IMAGE + r''' bash -c "$2"
'''


def build_on_ally(source: Path, directory: Path, options: list[str], jobs: int, targets: list[str],
                  sanitize: str | None) -> Path:
    """Syncs the source to the Ally, builds there in the toolchain container, copies the outputs back."""
    root = f"{ALLY_BUILDS}/{source.name}"
    subprocess.run(["ssh", ALLY, "mkdir", "-p", f"{root}/src"], check=True)
    checkout_sdk(source)
    subprocess.run(["rsync", "-a", "--delete", "--exclude", ".git", f"{source}/", f"{ALLY}:{root}/src/"], check=True)
    pin = dxc.pinned(source)
    if pin is not None:
        # The DXC release goes along; both machines run the same Fedora.
        subprocess.run(["rsync", "-a", "--delete", f"{dxc.install(pin).parent.parent}/", f"{ALLY}:{root}/dxc/"],
                       check=True)
        options = [*options, "-DFFX_DXC=/dxc/bin/dxc"]
    steps = [shlex.join(configure_command(Path("/src"), Path("/build"), options)),
             shlex.join(["cmake", "--build", "/build", "--target", *targets, "--parallel", str(jobs)])]
    runtime = f"libclang_rt.{'tsan' if sanitize == 'thread' else sanitize}.so"
    if sanitize:
        steps.append(f'cp "$(clang++ -print-file-name={runtime})" /build/')
    inside = " && ".join(steps)
    built = subprocess.run(["ssh", ALLY, shlex.join(["bash", "-s", "--", root, inside, directory.name])],
                           input=ALLY_SCRIPT, text=True, check=False)
    if built.returncode == 75:
        raise SystemExit("refused: a game or heavy job runs on the Ally (reason above); build when it ends")
    built.check_returncode()
    directory.mkdir(parents=True, exist_ok=True)
    # The renderer target builds a module; the others (test programs, the CP bench) executables.
    outputs = [f"{name}.so" if name == "kyty_gpu" else name for name in targets]
    if sanitize:
        outputs = [*outputs, runtime]
    for name in outputs:
        subprocess.run(["scp", "-q", f"{ALLY}:{root}/{directory.name}/{name}", str(directory / name)], check=True)
    return directory / "kyty_gpu.so" if targets == ["kyty_gpu"] else directory


def merge(raw: list[Path]) -> Path:
    check_tools("llvm-profdata")
    missing = [str(path) for path in raw if not path.is_file()]
    if missing:
        raise SystemExit(f"no such profile: {', '.join(missing)}")
    PROFILE.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["llvm-profdata", "merge", "-o", str(PROFILE), *map(str, raw)], check=True)
    return PROFILE


def build_jobs() -> int:
    """The jobs build_turn.py granted this build, else every core."""
    return int(os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL") or os.cpu_count())


def profile_copy(directory: Path) -> Path:
    """The profile in the build directory, under a name that changes with its contents."""
    data = PROFILE.read_bytes()
    copy = directory / f"pgo-{hashlib.sha256(data).hexdigest()[:16]}.profdata"
    if not copy.is_file():
        directory.mkdir(parents=True, exist_ok=True)
        for old in directory.glob("pgo-*.profdata"):
            old.unlink()
        copy.write_bytes(data)
    return copy


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--instrumented", action="store_true",
                      help="build the instrumented module into build/kyty-instrumented")
    mode.add_argument("--merge", nargs="+", type=Path, metavar="PROFRAW",
                      help=f"merge raw profiles into {PROFILE.relative_to(REPO)} (no build)")
    parser.add_argument("--source", type=Path, default=SOURCE,
                        help="a KytyPS5 checkout or worktree (default: external/KytyPS5)")
    parser.add_argument("--build-dir", type=Path,
                        help="build directory (default: build/kyty, or build/<worktree name>-build for --source)")
    parser.add_argument("--target", action="append", default=[], metavar="NAME",
                        help="build this target instead of kyty_gpu (repeatable), e.g. "
                        "shader_recompiler_compute_tests")
    parser.add_argument("--jobs", type=int, help="parallel compile jobs (default: what build_turn.py grants, else all CPUs; 6 on the Ally)")
    parser.add_argument("--sanitize", choices=("thread",),
                        help="worktree builds: build with ThreadSanitizer into build/<worktree name>-tsan-build "
                        "(the CP bench's kyty_cp_replay and test programs; the runtime is linked shared)")
    parser.add_argument("--diagnostics", action="store_true",
                        help="worktree builds: compile in the CP per-draw diagnostics (KYTY_CP_DIAGNOSTICS) "
                        "into build/<worktree name>-diag-build")
    parser.add_argument("--optimized", action="store_true",
                        help="with --build-dir: PGO and ThinLTO, as build/kyty is built")
    parser.add_argument("--on", choices=("pc", "ally"), default="pc",
                        help="where to compile (default: this PC; ally: worktree and plain builds, see above)")
    args = parser.parse_args(argv)
    if args.merge:
        print(merge(args.merge))
        return 0
    source = args.source.resolve()
    if not (source / "CMakeLists.txt").is_file():
        raise SystemExit(f"{source} is not a KytyPS5 checkout (git submodule update --init external/KytyPS5)")
    worktree = source != SOURCE.resolve()
    if args.optimized and (args.build_dir is None or not PROFILE.is_file()):
        raise SystemExit(f"--optimized needs --build-dir and the profile {PROFILE.relative_to(REPO)}")
    targets = args.target or ["kyty_gpu"]
    plain = ["-DKYTY_PGO_GENERATE=OFF", "-DKYTY_PGO_USE=", "-DKYTY_EMULATOR_IPO=OFF"]
    if args.instrumented:
        directory = args.build_dir or INSTRUMENTED
        options = ["-DKYTY_PGO_GENERATE=ON", "-DKYTY_PGO_USE=", "-DKYTY_EMULATOR_IPO=OFF"]
    elif args.sanitize:
        if not worktree:
            raise SystemExit("--sanitize builds worktrees only (--source <worktree>)")
        directory = args.build_dir or REPO / "build" / f"{source.name}-tsan-build"
        flags = f"-fsanitize={args.sanitize} -shared-libsan"
        # The shared runtime sits in Clang's resource directory, which is not on the loader's path.
        runtime = Path(subprocess.run(["clang++", "-print-file-name=libclang_rt.tsan.so"], check=True,
                                      capture_output=True, text=True).stdout.strip()).parent
        link = f"{flags} -Wl,-rpath,{runtime}"
        options = [*plain, f"-DCMAKE_C_FLAGS={flags}", f"-DCMAKE_CXX_FLAGS={flags}",
                   f"-DCMAKE_EXE_LINKER_FLAGS={link}", f"-DCMAKE_SHARED_LINKER_FLAGS={link}"]
    elif args.diagnostics:
        if not worktree:
            raise SystemExit("--diagnostics builds worktrees only (--source <worktree>)")
        directory = args.build_dir or REPO / "build" / f"{source.name}-diag-build"
        options = [*plain, "-DKYTY_CP_DIAGNOSTICS=ON"]
    elif (worktree or args.build_dir) and not args.optimized:
        directory = args.build_dir or REPO / "build" / f"{source.name}-build"
        options = plain
    elif PROFILE.is_file():
        check_tools("ld.lld")
        directory = (args.build_dir or BUILD).resolve()
        options = ["-DKYTY_PGO_GENERATE=OFF", f"-DKYTY_PGO_USE={profile_copy(directory)}", "-DKYTY_EMULATOR_IPO=ON",
                   "-DCMAKE_LINKER_TYPE=LLD"]
    else:
        directory, options = BUILD, plain
    if args.on == "ally":
        if args.instrumented or (options is not plain and not args.sanitize and not args.diagnostics):
            raise SystemExit("--on ally builds worktrees and plain builds only (no PGO or instrumented builds)")
        print(build_on_ally(source, directory.resolve(), options, min(args.jobs or 6, 6), targets,
                            args.sanitize))
        return 0
    installable = targets == ["kyty_gpu"] and (args.optimized or directory.resolve() == BUILD)
    with renderer_check.guarded(directory.resolve() / "kyty_gpu.so") if installable else contextlib.nullcontext():
        built = build(source, directory.resolve(), options, args.jobs or build_jobs(), targets)
    print(built)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
