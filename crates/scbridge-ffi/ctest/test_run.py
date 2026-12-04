"""Fault injection for the shell runner, including Bash's conditional-errexit trap."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "crates/scbridge-ffi/ctest/run.sh"
# The tools scripts/test.ps1 resolved (AGENTS.md "Building"): Git's bash by full path, and the directories of the real
# python3, rg and Git's coreutils for the runner's PATH. By name, Windows finds the WSL launcher for `bash` from some
# shells, and a PATH without Git's usr\bin or %USERPROFILE%\.local\bin has no mktemp or rg. Unset: the names, as before.
BASH = os.environ.get("SCBRIDGE_CTEST_BASH") or "bash"
TOOL_PATH = os.environ.get("SCBRIDGE_CTEST_PATH") or ""

class ShellRunnerTests(unittest.TestCase):
    def test_failed_steps_fail_even_when_sourced_in_a_conditional(self):
        for step in ("cc", "cancel", "smoke", "cmp", "tar", "python3", "cli", "cache_cli", "cache_miss"):
            for keep in ("0", "1"):
                with self.subTest(step=step, keep=keep), tempfile.TemporaryDirectory() as temporary:
                    temp = Path(temporary)
                    def executable(name, body):
                        path = temp / name
                        path.write_text("#!/bin/bash\n" + body)
                        path.chmod(0o755)
                        return str(path)
                    probe = executable("discover", "echo /synthetic/Data.p4k\n")
                    library = temp / "libscbridge.so"
                    library.touch()
                    executable("cc", '''[[ $FAIL_STEP == cc ]] && exit 9
while [[ $# -gt 0 ]]; do
  if [[ $1 == -o ]]; then shift; output=$1; fi
  shift
done
cat > "$output" <<'STUB'
#!/bin/bash
[[ $FAIL_STEP == ${0##*/} ]] && exit 9
if [[ $3 == smoke || $3 == bench ]]; then
  mkdir -p "$1"
  printf fixture > "$1/ffi.tar"
  printf fixture > "$1/no-animations.tar"
fi
exit 0
STUB
chmod +x "$output"
''')
                    cli = executable("cli", '''[[ $FAIL_STEP == cli ]] && exit 9
if [[ " $* " == *" --cache "* ]]; then
  [[ $FAIL_STEP == cache_cli ]] && exit 9
  if [[ $FAIL_STEP == cache_miss ]]; then echo 'cache: miss' >&2; exit 0; fi
fi
echo 'cache: hit' >&2
exit 0
''')
                    for name in ("cmp", "tar", "python3"):
                        executable(name, f'[[ $FAIL_STEP == {name} ]] && exit 9\nexit 0\n')
                    # The runner's work and cache roots inside this test's own directory: a concurrent run in the
                    # repository's out/ and cache/ is neither counted nor removed. os.pathsep: ';' on Windows.
                    out_root, cache_root = temp / "out", temp / "cache"
                    path = os.pathsep.join(p for p in (str(temp), TOOL_PATH, os.environ["PATH"]) if p)
                    env = dict(os.environ, PATH=path,
                               FAIL_STEP=step, SCBRIDGE_CTEST_KEEP=keep,
                               SCBRIDGE_CTEST_LIB=str(library), SCBRIDGE_CTEST_CLI=cli,
                               SCBRIDGE_CTEST_DISCOVER=probe,
                               SCBRIDGE_CTEST_OUT=str(out_root), SCBRIDGE_CTEST_CACHE=str(cache_root))
                    result = subprocess.run([BASH, "-c", 'source "$0" || exit "$?"', str(SCRIPT)],
                                            cwd=ROOT, env=env, capture_output=True, text=True)
                    # Everything the runner wrote lives under the temporary directory and goes with it.
                    after = set(out_root.glob("wp-r4-ctest.*")) if out_root.exists() else set()
                    self.assertEqual(result.returncode, 1 if step == "cache_miss" else 9, result.stdout + result.stderr)
                    self.assertEqual(len(after), 1 if keep == "1" else 0)
                    self.assertNotIn("C test: PASS", result.stdout)
                    # The cache directory is always removed, kept or not.
                    self.assertEqual(list(cache_root.glob("wp-r4-ctest.*")) if cache_root.exists() else [], [])

if __name__ == "__main__":
    unittest.main()
