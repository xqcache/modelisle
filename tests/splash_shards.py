"""Exercise the actual Splash command builder without importing any engine."""
import json
from pathlib import Path
import runpy
import sys
import tempfile
import types
from unittest.mock import patch

module = runpy.run_path(str(Path(__file__).resolve().parents[1] / "scripts/splash-control.py"))
command = module["command"]
profile = dict(port=8100, vision=True, maxContext="4K", maxMemory="27G", kvFormat="int8",
               maxConcurrentRequests=1, verifyRows="auto", idleRelease="30m",
               expertMemory="auto", offline=True, persistentCache=False)
worker = dict(profile=profile, settings={"active": "demo"})


def rejected():
    try:
        command(worker)
    except module["Error"]:
        return
    raise AssertionError("unsafe or mismatched component accepted")


with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp).resolve()
    cfg = base / "config"
    cfg.mkdir()
    root = base / "models"
    repo = root / "org/demo"
    repo.mkdir(parents=True)
    weight = repo / "Demo-Q4-00001-of-00002.gguf"
    weight.write_bytes(b"demo")
    projector = repo / "mmproj.gguf"
    projector.write_bytes(b"view")
    worker["projector"] = str(projector)
    seen = []

    def fake_launcher(args):
        first = Path(args[args.index("--model-dir") + 1])
        assert first.read_bytes() == b"demo"
        assert args[args.index("--mmproj") + 1] == str(projector)
        seen.append(first.with_name(first.name.replace("00001", "00002")).read_bytes())

    install = types.SimpleNamespace(launcher=types.SimpleNamespace(parse_args=fake_launcher))
    with patch.dict(sys.modules, install=install), patch.dict(command.__globals__, BASE=base, CONFIG=cfg):
        for name in ("Q8_0", "Q4_0"):
            table = repo / (name + ".gguf")
            table.write_bytes(name.encode())
            model = dict(id="demo", family="demo", sharedShard=name,
                         files=[dict(path=str(p.relative_to(root)), role=role, size=4)
                                for p, role in ((weight, "weight"), (table, "weight"), (projector, "vision"))])
            (cfg / "models.json").write_text(json.dumps(dict(models=[model])))
            folder = root / (".shards-" + name)
            folder.mkdir()
            first = folder / weight.name
            second = folder / weight.name.replace("00001", "00002")
            first.symlink_to(weight)
            worker["firstWeight"] = str(first)
            rejected()
            second.symlink_to(projector)
            rejected()
            second.unlink()
            second.symlink_to(table)
            command(worker)
            worker["projector"] = str(weight)
            rejected()
            worker["projector"] = str(projector)
            del worker["firstWeight"]
            rejected()
        assert seen == [b"Q8_0", b"Q4_0"]
