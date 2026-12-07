"""Check every installed byte before writing a local release receipt."""
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def git(*args):
    return subprocess.check_output(["git", "-C", ROOT, *args], encoding="utf-8").strip()


def digest(file):
    return sha256(file.read_bytes()).hexdigest()


def manifest(folder):
    return {file.relative_to(folder).as_posix(): digest(file)
            for file in sorted(folder.rglob("*")) if file.is_file()}


def match(expected, actual, name):
    problems = [key for key in expected.keys() | actual.keys() if expected.get(key) != actual.get(key)]
    if problems:
        raise ValueError(f"{name} differs in {len(problems)} files: {sorted(problems)[:10]}")


def check_source(revision):
    if git("rev-parse", "HEAD") != revision or git("status", "--porcelain", "--untracked-files=all", "--", ".", ":!TODO.md"):
        raise RuntimeError("Release inputs changed. Rebuild the candidate.")


def verify(bundle, revision, unpacker, probe):
    check_source(revision)
    version = (ROOT/"VERSION").read_text().strip()
    resources = bundle/"Contents/Resources"
    module = (resources/"moduleinfo.json").read_text(encoding="utf-8-sig")
    if json.loads(re.sub(r",\s*(?=[}\]])", "", module))["Version"] != version:
        raise ValueError("VST3 version mismatch")
    for source, packaged in [("desktop/ui","Editor/ui"), ("dist/Factory","Factory"), ("licenses","licenses")]:
        match(manifest(ROOT/source), manifest(resources/packaged), source)
    files = manifest(bundle)
    prefix = f"RigLoom-{version}-win-x64"
    out = ROOT/"releases"
    setup = out/f"{prefix}-Setup.exe"
    setup_hash = digest(setup)
    with tempfile.TemporaryDirectory(prefix="RigLoom-check-") as temp:
        work = Path(temp)
        subprocess.run([unpacker, "-x", "-y", setup], cwd=work, check=True, stdout=subprocess.DEVNULL, timeout=180)
        installed, = [p for p in work.rglob("RigLoom.vst3") if p.is_dir()]
        match(files, manifest(installed), "installer")
        subprocess.run([sys.executable, "-B", ROOT/"tests/ReleaseBundle.py", installed, "--probe", probe],
                       check=True, timeout=420)
        match(files, manifest(installed), "tested VST3")
        match(files, manifest(bundle), "staged VST3")
        portable = work/f"{prefix}-VST3.zip"
        with zipfile.ZipFile(portable, "x", zipfile.ZIP_DEFLATED, compresslevel=5) as archive:
            for key in files:
                archive.write(bundle/key, f"{bundle.name}/{key}")
        with zipfile.ZipFile(portable) as archive:
            match({f"{bundle.name}/{k}":v for k,v in files.items()},
                  {k:sha256(archive.read(k)).hexdigest() for k in archive.namelist()}, "portable VST3")
        check_source(revision)
        if digest(setup) != setup_hash:
            raise RuntimeError("Setup changed during verification")
        output = out/portable.name
        if output.exists():
            raise FileExistsError(output)
        shutil.copyfile(portable, output)
        if digest(output) != digest(portable):
            raise RuntimeError("Portable archive copy failed")
    receipt = dict(version=version, commit=revision, files=files,
                   sha256={setup.name:setup_hash, output.name:digest(output)})
    with (out/f"{prefix}-verified.json").open("x", encoding="utf-8") as target:
        json.dump(receipt, target, indent=2, ensure_ascii=False)
    print(f"PASS {len(files)} files in the installer and portable VST3 match {revision}")


if __name__ == "__main__":
    verify(Path(sys.argv[1]).resolve(), sys.argv[2], sys.argv[3], sys.argv[4])
