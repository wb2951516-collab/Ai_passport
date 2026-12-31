"""Runner: execute the official static gate (tools/validate.sh --static)
inside WSL against a native-filesystem copy of the firmware checkout.

The Windows checkout has CRLF line endings (git autocrlf), which the gate's
bash script cannot run under Linux; this runner copies the tree to the WSL
native filesystem, normalizes line endings on shell/python scripts, and
invokes the gate unmodified.
"""

import os
import pathlib
import shutil
import subprocess

SRC = "/mnt/d/AI-coding/Project_pending_iteration/Ai_passport/firmware/ai-passport"
DST = "/root/badge-fw"
ACTIONLINT = ("/mnt/c/Users/96258/AppData/Local/Microsoft/WinGet/Packages/"
              "rhysd.actionlint_Microsoft.Winget.Source_8wekyb3d8bbwe/actionlint.exe")


def normalize(root: str, suffixes) -> None:
    for p in pathlib.Path(root).rglob("*"):
        if p.is_file() and p.suffix in suffixes:
            data = p.read_bytes().replace(b"\r\n", b"\n")
            p.write_bytes(data)


shutil.rmtree(DST, ignore_errors=True)
shutil.copytree(SRC, DST)
normalize(DST, {".sh", ".py"})

# check_repo.py 用 git ls-files 枚举文本文件;本迭代目录的 firmware/ai-passport
# 不是嵌套 git 仓库,拷贝目标里补一个临时仓库(尊重其 .gitignore)让门禁可跑。
import subprocess as sp  # noqa: E402

for cmd in (["git", "init", "-q"], ["git", "add", "-A"]):
    r = sp.run(cmd, cwd=DST, capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit(f"git prep in {DST} failed: {r.stderr.strip()}")

env = dict(os.environ)
env["ACTIONLINT_BIN"] = ACTIONLINT
raise SystemExit(subprocess.run(["bash", "tools/validate.sh", "--static"],
                                cwd=DST, env=env).returncode)
