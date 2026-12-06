"""Removes finished agent worktrees of the KytyPS5 fork and the build directories kyty_build.py made for them.

Agents work in worktrees of external/KytyPS5 under build/ (build/wt-<task>) and build them into
build/<worktree name>-build. This tool cleans both up without hand-written `rm -rf`:

  worktree_gc.py                         list worktrees and build directories, and what --apply removes
  worktree_gc.py --apply                 remove build directories whose worktree no longer exists
  worktree_gc.py --apply wt-foo wt-bar   also remove these worktrees (submodules deinit first, then
                                         `git worktree remove`), their branch and their build directory

A build directory also stays while any other repository under external/ (AnyPS5...) has a worktree
of that name. A named worktree is refused when it has uncommitted changes to tracked files, or when its branch has
commits that are not in `astrobot` (pass --drop-unmerged to remove those commits with it). Build
directories other than build/<name>-build (build/kyty, build/kyty-instrumented, build/agent...) are
never touched; --keep NAME protects an orphan build directory. Without --apply nothing is removed.

Output: one line per worktree and build directory with its size and what happens to it.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
EXTERNAL = REPO / "external"
FORK = EXTERNAL / "KytyPS5"
BUILD = REPO / "build"
BASE_BRANCH = "astrobot"
BUILD_SUFFIX = "-build"


def git(*args: str, cwd: Path = FORK, check: bool = True) -> str:
    return subprocess.run(["git", "-C", str(cwd), *args], capture_output=True, text=True, check=check).stdout


def worktrees(repo: Path = FORK) -> dict[str, tuple[Path, str]]:
    """Worktree name -> (path, branch) for a repository's worktrees under build/."""
    found, path, branch = {}, None, ""
    for line in [*git("worktree", "list", "--porcelain", cwd=repo).splitlines(), ""]:
        if line.startswith("worktree "):
            path = Path(line.removeprefix("worktree "))
        elif line.startswith("branch "):
            branch = line.removeprefix("branch refs/heads/")
        elif not line and path is not None:
            if path.parent == BUILD:
                found[path.name] = (path, branch)
            path, branch = None, ""
    return found


def size(path: Path) -> str:
    return subprocess.run(["du", "-sh", str(path)], capture_output=True, text=True).stdout.split("\t")[0] or "?"


def refusal(path: Path, branch: str, drop_unmerged: bool) -> str:
    dirty = [line for line in git("status", "--porcelain", cwd=path).splitlines() if not line.startswith("??")]
    if dirty:
        return f"{len(dirty)} uncommitted changes to tracked files"
    if branch and not drop_unmerged:
        ahead = git("rev-list", "--count", f"{BASE_BRANCH}..{branch}").strip()
        if ahead != "0":
            return f"branch {branch} has {ahead} commits not in {BASE_BRANCH} (--drop-unmerged removes them)"
    return ""


def remove_worktree(path: Path, branch: str) -> None:
    git("submodule", "deinit", "--all", "-f", cwd=path, check=False)
    git("worktree", "remove", "--force", str(path))
    if branch:
        git("branch", "-D", branch)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", help="worktrees to remove (directory names under build/, e.g. wt-foo)")
    parser.add_argument("--apply", action="store_true", help="remove; without it only list what would go")
    parser.add_argument("--drop-unmerged", action="store_true",
                        help=f"remove named worktrees even if their branch has commits not in {BASE_BRANCH}")
    parser.add_argument("--keep", action="append", default=[], metavar="NAME",
                        help="protect this orphan build directory (e.g. wt-pass3-build); repeatable")
    args = parser.parse_args(argv)
    trees = worktrees()
    unknown = [name for name in args.names if name not in trees]
    if unknown:
        raise SystemExit(f"not a worktree under {BUILD}: {', '.join(unknown)}")
    verb = "removed" if args.apply else "would remove"
    failed = False
    removed = set()
    for name, (path, branch) in sorted(trees.items()):
        if name not in args.names:
            print(f"keep     {name} ({branch or 'detached'}, {size(path)})")
            continue
        reason = refusal(path, branch, args.drop_unmerged)
        if reason:
            print(f"REFUSED  {name}: {reason}")
            failed = True
            continue
        print(f"{verb} {name} and branch {branch or '-'} ({size(path)})")
        removed.add(name)
        if args.apply:
            remove_worktree(path, branch)
    live = set(trees) - removed
    for repo in sorted(EXTERNAL.iterdir()):
        if repo != FORK and (repo / ".git").exists():
            live |= set(worktrees(repo))
    for directory in sorted(BUILD.glob(f"*{BUILD_SUFFIX}")):
        owner = directory.name.removesuffix(BUILD_SUFFIX)
        if owner in live or directory.name in args.keep or not directory.is_dir():
            print(f"keep     {directory.name}")
            continue
        print(f"{verb} {directory.name} ({size(directory)}, no worktree {owner})")
        if args.apply:
            shutil.rmtree(directory)
    if not args.apply:
        print("dry run: nothing removed (--apply removes)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
