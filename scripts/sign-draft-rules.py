"""Sign a data-only DFlash2 rules snapshot for the ModelIsle update feed."""
import argparse
import base64
import json
from pathlib import Path
import subprocess
import time

resources = Path(__file__).resolve().parents[1] / "resources"
parser = argparse.ArgumentParser()
parser.add_argument("--key", type=Path, default=Path.home() / "Library/Application Support/ModelIsle/Signing/draft-rules.pem")
parser.add_argument("--input", type=Path, default=resources / "draft-capabilities.json")
parser.add_argument("--out", type=Path, default=resources / "draft-capabilities.signed.json")
args = parser.parse_args()
public = subprocess.check_output(["openssl", "rsa", "-in", str(args.key), "-RSAPublicKey_out", "-outform", "DER"])
if public != base64.b64decode((resources / "draft-rules-public.b64").read_bytes()):
    parser.error("Key does not match the pinned public key")
rules = json.loads(args.input.read_text(encoding="utf-8"))
if not isinstance(rules, list) or not rules:
    parser.error("Missing draft rules")
payload = json.dumps(dict(schema=1, serial=int(time.time()), rules=rules),
                     separators=(",", ":"), sort_keys=True).encode()
signature = subprocess.check_output(["openssl", "dgst", "-sha256", "-sign", str(args.key)], input=payload)
args.out.write_text(json.dumps(dict(payload=base64.b64encode(payload).decode(),
                                   signature=base64.b64encode(signature).decode()), indent=2) + "\n")
