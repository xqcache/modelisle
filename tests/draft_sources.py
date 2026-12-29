"""Offline DFlash2 discovery, exact selection and per-engine update checks."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def cli(*args, code=0):
    p = subprocess.run([sys.argv[1], *args, "--json", "--offline"], env=env,
                       capture_output=True, encoding="utf-8", timeout=12)
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    return json.loads(p.stderr if code else p.stdout)


def cache(suffix, data):
    url = "https://hf-mirror.com/api/models" + suffix
    key = hashlib.sha256(url.encode()).hexdigest()
    (root / "cache/metadata" / f"cli-{key}.json").write_text(json.dumps(data))


def blob(file):
    return dict(rfilename=file, size=13, lfs=dict(sha256="b"*64))


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    env = dict(os.environ, MODELISLE_HOME=tmp, LLM_STUDIO_HOME=tmp)
    for name in ("config", "run", "models", "cache/metadata"):
        (root / name).mkdir(parents=True)
    repo = "vendor/Example-8B-assistant"
    target = dict(id="one", family="Example-8B", repo="org/Example-8B-GGUF", quant="Q4_K_M")
    other = dict(target, id="two")
    config = root / ("config/windows" if os.name == "nt" else "config")
    config.mkdir(exist_ok=True)
    catalog = config / "models.json"
    catalog.write_text(json.dumps(dict(models=[other, target])))
    before = catalog.read_bytes()
    file = "dflash2-Example-8B-Q4_0.gguf"
    source = dict(id=repo, sha="a"*40, siblings=[
        blob(file), blob("more/"+file), blob("dflash2-Q8_0.gguf"),
        blob("mmproj-Q8_0.gguf"), blob("main.gguf"), dict(rfilename="dflash2-Q3.gguf", size=42)])
    mixed = dict(id=target["repo"], sha="c"*40, siblings=[blob("main.gguf"), blob(file)])
    wrong = dict(id="org/Example-30B-DFlash2", sha="d"*40, siblings=[blob("Q8_0.gguf")])
    legacy = dict(id="org/Example-8B-DFlash", sha="e"*40, siblings=[blob("Q8_0.gguf")])
    for card in (source, mixed, wrong, legacy):
        cache("/"+card["id"]+"?blobs=true", card)
    cache("?search=Example-8B&full=true&cardData=true&limit=100", [source, mixed, wrong, legacy])
    search = ("draft", "search", "one", "--engine", "llama")
    rows = cli(*search)["items"]
    assert len(rows) == 4 and {r["repo"] for r in rows} == {repo, mixed["id"]}, rows
    sidecars = ["dflash-Example-8B-Q4_0.gguf", "sub/DFlash_Example-8B-Q8_0.gguf"]
    mixed["siblings"].extend(blob(n) for n in sidecars + [
        "notdflash-Q4.gguf", "mmproj-dflash.gguf", "dflash-lora.gguf", "dflash-Example-30B.gguf",
        "dflash-00001-of-00002.gguf", "dflash3-Q8.gguf", "dflash-main.safetensors"])
    external = dict(id="other/Example-8B-GGUF", sha="2"*40,
                    siblings=[blob("main.gguf"), blob("DFlash-Example-Q5_K_M.gguf")])
    for card in (mixed, external):
        cache("/"+card["id"]+"?blobs=true", card)
    cache("?search=Example-8B&full=true&cardData=true&limit=100", [source, mixed, wrong, legacy, external])
    result = cli(*search)
    rows = result["items"]
    assert [r["file"] for r in rows if r["repo"] == mixed["id"]] == [file, *sidecars], rows
    assert (result["sourceCount"], result["versionCount"]) == (3, 7)
    assert [r["repo"] for r in rows[:3]] == [mixed["id"]]*3
    assert rows[0]["compatibility"] == "candidate" and rows[1]["compatibility"] == "unknown"
    assert len(cli(*search, "--query", external["id"])["items"]) == 1
    assert len(cli(*search, "--query", "https://huggingface.co/"+repo)["items"]) == 3
    assert len(cli(*search, "--query", "assistant")["items"]) == 3
    assert not cli(*search, "--query", wrong["id"])["items"]
    packed = dict(id="example/Example-8B-INT4-assistant", sha="9"*40,
                  config=dict(architectures=["DFlash2DraftModel"], quantization_config=dict(format="packed")),
                  siblings=[blob("model.safetensors"), dict(rfilename="config.json", size=12, blobId="6"*40)])
    cache("/"+packed["id"]+"?blobs=true", packed)
    mismatch = cli(*search, "--query", packed["id"])
    assert not mismatch["items"] and mismatch["otherFormats"] == ["Safetensors"]
    if sys.platform == "darwin":
        hit = cli("draft", "search", "one", "--engine", "splash", "--query", packed["id"])["items"]
        assert len(hit) == 1 and hit[0]["compatibility"] == "unknown"
        release = root / "engines/splash/release.json"
        release.parent.mkdir(parents=True, exist_ok=True)
        args = ("draft", "search", "one", "--engine", "splash", "--query", packed["id"])
        splash_link = ("draft", "link", "one", "--engine", "splash", "--repo", packed["id"], "--dry-run")
        def assess(version, quant=None, override=None, **extra):
            release.write_text(json.dumps(dict(version=version, draftCapabilities=override)))
            config_data = dict(architectures=["DFlash2DraftModel"])
            if quant is not None:
                config_data["quantization_config"] = quant
            cache("/"+packed["id"]+"?blobs=true", dict(packed, config=config_data, **extra))
            row = cli(*args)["items"][0]
            assert row["engineVersion"] == version
            return row

        q = dict(quant_method="fractional_q4", bits=4, format="packed")
        assert assess("1.9.0")["compatibility"] == "supported"
        assert assess("1.9.0", q)["compatibility"] == "incompatible"
        cli(*splash_link, code=3)
        assert assess("1.9.1", q)["compatibilityReason"] == "check-local-group-size"
        assert cli(*splash_link)["compatibility"] == "supported"
        assert assess("1.9.2", dict(q, group_size=256))["compatibility"] == "supported"
        local_dir = "_shared/DFlash2/local-profile-test"
        local_pkg = root / "models" / local_dir
        local_pkg.mkdir(parents=True)
        (local_pkg / "studio-draft.json").write_text(json.dumps(dict(folder=local_dir, engine="splash")))
        bind = ("draft", "bind", "one", "--engine", "splash", "--folder", local_dir, "--dry-run")
        for group, code in [(128, 3), (256, 0), (None, 3)]:
            fields = dict(q, group_size=group) if group else q
            (local_pkg / "config.json").write_text(json.dumps(dict(
                architectures=["DFlash2DraftModel"], quantization_config=fields)))
            cli(*bind, code=code)
        for name in ("config.json", "studio-draft.json"):
            (local_pkg / name).unlink()
        for directory in (local_pkg, local_pkg.parent, local_pkg.parent.parent):
            directory.rmdir()
        for bad in [dict(q, group_size=128), dict(q, bits=8), dict(q, format="other"),
                    dict(quant_method="modelopt"), dict(quant_method="exl3")]:
            assert assess("1.9.2", bad)["compatibility"] == "incompatible"
            cli(*splash_link, code=3)
        for quant in [None, dict(bits=4)]:
            assert assess("1.9.2", quant, library_name="mlx", tags=["8-bit"])["compatibility"] == "incompatible"
        assert assess("1.9.2", dict(format="packed"))["compatibility"] == "unknown"
        custom = dict(engine="splash", version="3.0.0", format="Safetensors",
                      architectures=["DFlash2DraftModel"], profiles=[dict(label="Other", quant_method="example")])
        assert assess("3.0.1", q, custom)["compatibilityReason"] == "unknown-version"
        assert assess("3.0.0", q, custom)["compatibility"] == "incompatible"
        assert assess("3.0.0", dict(quant_method="example"), custom)["compatibility"] == "supported"
        release.unlink()
    if os.name == "posix":
        llama_release = root / "engines/llama.cpp/release.json"
        llama_release.parent.mkdir(parents=True, exist_ok=True)
        llama_release.write_text(json.dumps(dict(version="b13368")))
        gguf = cli(*search)["items"]
        assert gguf[0]["compatibility"] == "supported" and gguf[1]["compatibility"] == "unknown"
        assert gguf[0]["ruleSource"] == "builtin"
        marker = llama_release.parent / "llama-server"
        marker.write_bytes(b"\0draft-simple\0draft-dflash2\0")
        assert cli(*search)["ruleSource"] == "probe"
        assert not (root / "cache/metadata/draft-capabilities.check.json").exists()
    cli(*search, "--query", "https://invalid.test/"+repo, code=2)
    cli("draft", "search", "one", "--engine", "unknown", code=2)
    link = ("draft", "link", "one", "--engine", "llama", "--repo", repo, "--dry-run")
    cli(*link, code=3)
    cli(*link, "--quant", "Q4_0", code=3)
    cli(*link, "--file", "main.gguf", code=4)
    plan = cli(*link, "--file", file, "--direct")
    assert plan["id"] == "one" and plan["file"] == file and plan["revision"] == source["sha"]
    assert plan["downloadBytes"] == 13 and plan["route"] == "direct"
    assert catalog.read_bytes() == before and not list((root / "models").iterdir())
    folder = "_shared/DFlash2/pkg-test"
    pkg = root / "models" / folder
    pkg.mkdir(parents=True)
    stub = b"tiny fixture!"
    (pkg / "draft.gguf").write_bytes(stub)
    sha = hashlib.sha256(stub).hexdigest()
    source["siblings"][0]["lfs"]["sha256"] = sha
    cache("/"+repo+"?blobs=true", source)
    manifest = dict(repo=repo, engine="llama", folder=folder, revision=source["sha"], sourceFile=file,
                    files=[dict(path=folder+"/draft.gguf", size=len(stub), sha256=sha)])
    (pkg / "studio-draft.json").write_text(json.dumps(manifest))
    other["draftBindings"] = dict(llama=folder)
    catalog.write_text(json.dumps(dict(models=[other, target])))
    local = cli(*link, "--file", file)
    assert local["status"] == "installed" and local["downloadBytes"] == 0, local
    target["draftBindings"] = dict(llama=folder)
    target["draft"] = "_shared/DFlash2/legacy"
    catalog.write_text(json.dumps(dict(models=[other, target])))
    before = catalog.read_bytes()
    assert cli(*link, "--file", file)["status"] == "linked"
    assert cli(*search)["items"][0]["repo"] == mixed["id"]
    update = ("update", "one", "--draft", "--dry-run")
    cli(*update, code=3)
    source["sha"] = "c"*40
    cache("/"+repo+"?blobs=true", source)
    assert not cli(*update, "--engine", "llama")["available"]
    source["siblings"][0]["lfs"]["sha256"] = "f"*64
    cache("/"+repo+"?blobs=true", source)
    assert cli(*link, "--file", file)["status"] == "update"
    assert cli(*update, "--engine", "llama")["available"]
    checks = cli("check", "--all", "--draft", "--engine", "llama")["items"]
    assert len(checks) == 1 and checks[0]["status"] == "update", checks
    assert checks[0]["linkedModels"] == ["two", "one"]
    if os.name == "posix":
        # Simulate a tool build that explicitly disables draft support.
        disabled = dict(engine="llama", version="b13368", format="GGUF", supported=False)
        llama_release.write_text(json.dumps(dict(version="b13368", draftCapabilities=disabled)))
        checked = cli("check", "one", "--draft", "--engine", "llama")["items"][0]
        assert checked["status"] == "incompatible" and not checked["available"], checked
        cli(*update, "--engine", "llama", code=3)
        cli("draft", "bind", "two", "--engine", "llama", "--folder", folder, "--dry-run", code=3)
        llama_release.write_text(json.dumps(dict(version="b13368")))
    assert catalog.read_bytes() == before and (pkg / "draft.gguf").read_bytes() == stub

    if os.name == "posix":
        import pty
        import select
        import fcntl
        import termios
        import struct
        import time

        (config / "settings.json").write_text(json.dumps(dict(language="en-US", defaultEngine="llama")))
        env.update(TERM="xterm-256color", HF_HUB_OFFLINE="1")
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 90, 0, 0))
        proc = subprocess.Popen([sys.argv[1], "tui"], env=env, stdin=slave, stdout=slave, stderr=slave)

        def expect(text, keys=b""):
            if keys:
                os.write(master, keys)
            data = b""
            deadline = time.monotonic() + 5
            terms = (text,) if isinstance(text, str) else text
            while not all(term.encode() in data for term in terms):
                assert time.monotonic() < deadline, (text, data[-800:])
                if select.select([master], [], [], .1)[0]:
                    data += os.read(master, 16384)

        try:
            expect("ID  two")
            expect("Local bindings", b"d")
            expect("Enter Confirm", b"x")
            expect("No change", b"\x1b")
            expect(folder, b"l")
            expect("Enter Search", b"/")
            # Wait for the last row of each completed frame. A prior frame's
            # trailing bytes must not trigger Enter while a refresh is busy.
            frame = ("Sources 1", "Format supported", "Probe", "Q8_0", "Check compatibility before linking.")
            expect(frame, repo.encode()+b"\r")
            expect(frame, b"r")
            expect("Enter Confirm", b"\r")
            expect("No change", b"\x1b")
            expect("Local models", b"\x1b")
            expect("Files and status", b"f")
            expect("Check complete", b"v")
            expect("Local models", b"\x1b")
            expect("\033[?1049l", b"q")
            assert proc.wait(timeout=5) == 0
            assert catalog.read_bytes() == before
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            os.close(master)
            os.close(slave)

    def binding():
        return next(row for row in cli("draft", "bindings", "two")["items"] if row["id"] == "llama")

    assert binding()["file"] == file
    cli("draft", "unlink", "two", "--engine", "llama", "--yes")
    assert not binding()["folder"] and (pkg / "draft.gguf").read_bytes() == stub
    assert json.loads(catalog.read_text())["models"][1]["draftBindings"]["llama"] == folder
    cli("draft", "bind", "two", "--engine", "llama", "--folder", folder, "--yes")
    assert binding()["folder"] == folder

    relative = target["repo"] + "/main.gguf"
    weight = root / "models" / relative
    weight.parent.mkdir(parents=True)
    target.update(revision="c"*40, parts=1, files=[dict(role="weight", path=relative, sha256=sha, size=len(stub))])
    catalog.write_text(json.dumps(dict(models=[other, target])))

    def state(*flags):
        p = subprocess.run([sys.argv[1], "verify", "one", "--engine", "llama", "--json", *flags],
                           env=env, capture_output=True, text=True, timeout=10)
        assert p.returncode in (0, 4), p.stderr
        return json.loads(p.stdout)["rows"][0]["state"]

    assert state() == "missing"
    assert cli("repair", "one", "--dry-run")["paths"] == [relative]
    weight.write_bytes(b"?" * len(stub))
    assert state() == "present" and state("--sha256") == "hash" and state() == "hash"
    local = root / "replacement"
    local.write_bytes(b"!" * len(stub))
    restore = ("repair", "one", "--file", "main.gguf", "--from", str(local), "--yes")
    cli(*restore, code=3)
    assert weight.read_bytes() == b"?" * len(stub)
    local.write_bytes(stub)
    cli(*restore)
    assert weight.read_bytes() == stub and state("--sha256") == "verified"
    weight.write_bytes(stub[:-1])
    assert state() == "size"
