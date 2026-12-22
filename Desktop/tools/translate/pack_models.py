#!/usr/bin/env python3
"""Package and Ed25519-sign on-device translation models for static hosting.

Examples:
  # Generate a signing key outside the repository (mode 0600) and print only the public key:
  python3 Desktop/tools/translate/pack_models.py --new-key ~/.config/open-translate/signing.key

  # Pack pinned local proof models with SHA-256 verification and sign with a key file:
  python3 Desktop/tools/translate/pack_models.py \
    --from-dir /path/to/.re/translate \
    --sha256sums /path/to/.re/translate/SHA256SUMS.txt \
    --out /tmp/upload-dir --key ~/.config/open-translate/signing.key --serial 1

  # Pack for tests using an in-memory throwaway key:
  python3 Desktop/tools/translate/pack_models.py \
    --from-dir /path/to/.re/translate --out /tmp/test-cdn --ephemeral-key --serial 1

  # Measure total compressed hosting size across all Release languages:
  python3 Desktop/tools/translate/pack_models.py --measure-all
"""

from __future__ import annotations

import argparse
import base64
import concurrent.futures
import datetime
import gzip
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path
from typing import Any

DEFAULT_DB_URL = (
    "https://storage.googleapis.com/"
    "moz-fx-translations-data--303e-prod-translations-data/db/models.json"
)
ARCH_PREFERENCE = ("base-memory", "base", "tiny")

LANGUAGE_NAMES: dict[str, str] = {
    "af": "Afrikaans",
    "ar": "Arabic",
    "az": "Azerbaijani",
    "be": "Belarusian",
    "bg": "Bulgarian",
    "bn": "Bengali",
    "bs": "Bosnian",
    "ca": "Catalan",
    "cs": "Czech",
    "cy": "Welsh",
    "da": "Danish",
    "de": "German",
    "el": "Greek",
    "en": "English",
    "eo": "Esperanto",
    "es": "Spanish",
    "et": "Estonian",
    "eu": "Basque",
    "fa": "Persian",
    "fi": "Finnish",
    "fr": "French",
    "ga": "Irish",
    "gl": "Galician",
    "gu": "Gujarati",
    "he": "Hebrew",
    "hi": "Hindi",
    "hr": "Croatian",
    "hu": "Hungarian",
    "hy": "Armenian",
    "id": "Indonesian",
    "is": "Icelandic",
    "it": "Italian",
    "ja": "Japanese",
    "ka": "Georgian",
    "kk": "Kazakh",
    "kn": "Kannada",
    "ko": "Korean",
    "lt": "Lithuanian",
    "lv": "Latvian",
    "mk": "Macedonian",
    "ml": "Malayalam",
    "mr": "Marathi",
    "ms": "Malay",
    "mt": "Maltese",
    "nb": "Norwegian Bokmal",
    "nl": "Dutch",
    "nn": "Norwegian Nynorsk",
    "pl": "Polish",
    "pt": "Portuguese",
    "ro": "Romanian",
    "ru": "Russian",
    "sk": "Slovak",
    "sl": "Slovenian",
    "sq": "Albanian",
    "sr": "Serbian",
    "sv": "Swedish",
    "ta": "Tamil",
    "te": "Telugu",
    "th": "Thai",
    "tr": "Turkish",
    "uk": "Ukrainian",
    "ur": "Urdu",
    "vi": "Vietnamese",
    "zh": "Chinese",
}


def _repo_root() -> Path:
    return Path(__file__).resolve().parents[3]


def _is_inside_repo(path: Path) -> bool:
    repo = _repo_root().resolve()
    target = path.resolve(strict=False)
    try:
        target.relative_to(repo)
        return True
    except ValueError:
        return False


def generate_ed25519_keypair() -> tuple[bytes, bytes]:
    """Return (private_32_bytes, public_32_bytes)."""
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import ed25519

        priv = ed25519.Ed25519PrivateKey.generate()
        priv_raw = priv.private_bytes(
            serialization.Encoding.Raw,
            serialization.PrivateFormat.Raw,
            serialization.NoEncryption(),
        )
        pub_raw = priv.public_key().public_bytes(
            serialization.Encoding.Raw,
            serialization.PublicFormat.Raw,
        )
        return priv_raw, pub_raw
    except ImportError:
        with tempfile.TemporaryDirectory() as td:
            pem = Path(td) / "k.pem"
            subprocess.run(
                ["openssl", "genpkey", "-algorithm", "ED25519", "-out", str(pem)],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )
            txt = subprocess.check_output(
                ["openssl", "pkey", "-in", str(pem), "-text", "-noout"],
                text=True,
            )
            priv_m = re.search(r"priv:\s*([0-9a-fA-F:\s]+?)pub:", txt, re.S)
            pub_m = re.search(r"pub:\s*([0-9a-fA-F:\s]+)", txt, re.S)
            if not priv_m or not pub_m:
                raise RuntimeError("Failed to parse OpenSSL Ed25519 key")
            priv_raw = bytes.fromhex(re.sub(r"[^0-9a-fA-F]", "", priv_m.group(1)))
            pub_raw = bytes.fromhex(re.sub(r"[^0-9a-fA-F]", "", pub_m.group(1)))
            return priv_raw, pub_raw


def public_from_private(priv_raw: bytes) -> bytes:
    if len(priv_raw) != 32:
        raise ValueError("Ed25519 private key must be 32 raw bytes")
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric import ed25519

    priv = ed25519.Ed25519PrivateKey.from_private_bytes(priv_raw)
    return priv.public_key().public_bytes(
        serialization.Encoding.Raw,
        serialization.PublicFormat.Raw,
    )


def sign_ed25519(priv_raw: bytes, payload: bytes) -> bytes:
    """Sign exact raw payload bytes and return 64-byte Ed25519 signature."""
    if len(priv_raw) != 32:
        raise ValueError("Ed25519 private key must be 32 raw bytes")
    from cryptography.hazmat.primitives.asymmetric import ed25519

    priv = ed25519.Ed25519PrivateKey.from_private_bytes(priv_raw)
    return priv.sign(payload)


def verify_ed25519(pub_raw: bytes, payload: bytes, signature: bytes) -> bool:
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric import ed25519

    pub = ed25519.Ed25519PublicKey.from_public_bytes(pub_raw)
    try:
        pub.verify(signature, payload)
        return True
    except InvalidSignature:
        return False


def create_key_file(path: Path) -> str:
    """Create a mode-0600 private key outside the repository; return base64 public key."""
    if _is_inside_repo(path):
        raise SystemExit(
            f"Refusing to create a private key inside the repository: {path}"
        )
    if path.exists():
        raise SystemExit(f"Key file already exists: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    priv_raw, pub_raw = generate_ed25519_keypair()
    encoded = base64.b64encode(priv_raw).decode("ascii") + "\n"
    fd = os.open(str(path), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        os.fchmod(fd, 0o600)
        os.write(fd, encoded.encode("ascii"))
    finally:
        os.close(fd)
    return base64.b64encode(pub_raw).decode("ascii")


def load_key_file(path: Path) -> tuple[bytes, bytes]:
    raw_text = path.read_text(encoding="utf-8").strip()
    if raw_text.startswith("-----BEGIN"):
        from cryptography.hazmat.primitives import serialization

        key = serialization.load_pem_private_key(raw_text.encode("utf-8"), password=None)
        priv_raw = key.private_bytes(
            serialization.Encoding.Raw,
            serialization.PrivateFormat.Raw,
            serialization.NoEncryption(),
        )
        return priv_raw, public_from_private(priv_raw)
    priv_raw = base64.b64decode(raw_text)
    return priv_raw, public_from_private(priv_raw)


def load_sha256sums(path: Path) -> dict[str, str]:
    """Map basename -> expected lowercase sha256 hex."""
    out: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        if len(parts) != 2:
            continue
        digest, rel = parts[0].lower(), parts[1].strip()
        if re.fullmatch(r"[0-9a-f]{64}", digest):
            out[Path(rel).name] = digest
            out[rel] = digest
    return out


def inspect_gzip_file(
    gz_path: Path,
    expected_comp_sha: str | None = None,
    expected_uncomp_sha: str | None = None,
    expected_uncomp_size: int | None = None,
) -> dict[str, Any]:
    comp_bytes = gz_path.read_bytes()
    comp_sha = hashlib.sha256(comp_bytes).hexdigest()
    if expected_comp_sha and comp_sha != expected_comp_sha.lower():
        raise ValueError(
            f"Compressed SHA-256 mismatch for {gz_path.name}: "
            f"got {comp_sha}, expected {expected_comp_sha}"
        )
    uncomp_bytes = gzip.decompress(comp_bytes)
    uncomp_sha = hashlib.sha256(uncomp_bytes).hexdigest()
    if expected_uncomp_sha and uncomp_sha != expected_uncomp_sha.lower():
        raise ValueError(
            f"Uncompressed SHA-256 mismatch for {gz_path.name}: "
            f"got {uncomp_sha}, expected {expected_uncomp_sha}"
        )
    if expected_uncomp_size is not None and len(uncomp_bytes) != expected_uncomp_size:
        raise ValueError(
            f"Uncompressed size mismatch for {gz_path.name}: "
            f"got {len(uncomp_bytes)}, expected {expected_uncomp_size}"
        )
    return {
        "compressed_bytes": len(comp_bytes),
        "uncompressed_bytes": len(uncomp_bytes),
        "compressed_sha256": comp_sha,
        "uncompressed_sha256": uncomp_sha,
    }


def build_manifest_and_sign(
    out_dir: Path,
    models: list[dict[str, Any]],
    priv_raw: bytes,
    serial: int = 1,
) -> tuple[Path, Path, str]:
    """Write manifest.json and manifest.json.sig in `out_dir`; return paths + base64 pubkey."""
    if serial < 1:
        raise ValueError("serial must be >= 1")
    lang_codes: set[str] = set()
    for m in models:
        lang_codes.add(m["from"])
        lang_codes.add(m["to"])
    languages = [
        {"code": code, "name": LANGUAGE_NAMES.get(code, code.upper())}
        for code in sorted(lang_codes)
    ]
    manifest = {
        "schema_version": 1,
        "serial": serial,
        "generated_at": datetime.datetime.now(datetime.timezone.utc).strftime(
            "%Y-%m-%dT%H:%M:%SZ"
        ),
        "languages": languages,
        "models": sorted(models, key=lambda item: item["pair"]),
    }
    raw_json = (json.dumps(manifest, indent=2, sort_keys=False) + "\n").encode("utf-8")
    sig_raw = sign_ed25519(priv_raw, raw_json)
    pub_raw = public_from_private(priv_raw)
    if not verify_ed25519(pub_raw, raw_json, sig_raw):
        raise RuntimeError("Self-check signature verification failed")

    out_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = out_dir / "manifest.json"
    sig_path = out_dir / "manifest.json.sig"
    manifest_path.write_bytes(raw_json)
    sig_path.write_text(base64.b64encode(sig_raw).decode("ascii") + "\n", encoding="ascii")
    return manifest_path, sig_path, base64.b64encode(pub_raw).decode("ascii")


def pack_local_dir(
    source_dir: Path,
    out_dir: Path,
    priv_raw: bytes,
    serial: int = 1,
    version: str = "1.0.0",
    sha256sums_path: Path | None = None,
    pairs_filter: set[str] | None = None,
) -> dict[str, Any]:
    """Pack `models-<pair>-*/` folders from `source_dir` into `out_dir`."""
    expected_sums = load_sha256sums(sha256sums_path) if sha256sums_path else {}
    packed_models: list[dict[str, Any]] = []
    total_comp = 0
    total_uncomp = 0

    for subdir in sorted(source_dir.iterdir()):
        if not subdir.is_dir():
            continue
        m = re.match(r"^models-([a-z]{4})-(.+)$", subdir.name)
        if not m:
            continue
        pair = m.group(1)
        if pairs_filter and pair not in pairs_filter:
            continue
        src_lang, dst_lang = pair[:2], pair[2:]
        model_gz = subdir / f"model.{pair}.intgemm.alphas.bin.gz"
        lex_gz = subdir / f"lex.50.50.{pair}.s2t.bin.gz"
        vocab_gz = subdir / f"vocab.{pair}.spm.gz"
        for required in (model_gz, lex_gz, vocab_gz):
            if not required.is_file():
                raise FileNotFoundError(f"Missing expected model file: {required}")

        dest_rel_dir = Path("models") / pair / version
        dest_dir = out_dir / dest_rel_dir
        dest_dir.mkdir(parents=True, exist_ok=True)

        file_meta: dict[str, Any] = {}
        for kind, gz_file in (("model", model_gz), ("lex", lex_gz), ("vocab", vocab_gz)):
            plain_name = gz_file.name[:-3]
            info = inspect_gzip_file(
                gz_file,
                expected_comp_sha=expected_sums.get(gz_file.name),
                expected_uncomp_sha=expected_sums.get(plain_name),
            )
            shutil.copyfile(gz_file, dest_dir / gz_file.name)
            file_meta[kind] = {
                "path": (dest_rel_dir / gz_file.name).as_posix(),
                **info,
            }
            total_comp += info["compressed_bytes"]
            total_uncomp += info["uncompressed_bytes"]

        packed_models.append(
            {
                "pair": pair,
                "from": src_lang,
                "to": dst_lang,
                "version": version,
                "gemm_precision": "int8shiftAlphaAll",
                "files": file_meta,
            }
        )

    if not packed_models:
        raise RuntimeError(f"No models-<pair>-* directories found in {source_dir}")

    manifest_path, sig_path, pub_b64 = build_manifest_and_sign(
        out_dir, packed_models, priv_raw, serial=serial
    )
    return {
        "pairs": len(packed_models),
        "total_compressed_bytes": total_comp,
        "total_uncompressed_bytes": total_uncomp,
        "manifest": str(manifest_path),
        "signature": str(sig_path),
        "public_key": pub_b64,
        "serial": serial,
    }


def select_release_models(db: dict[str, Any]) -> dict[str, dict[str, Any]]:
    selected: dict[str, dict[str, Any]] = {}
    for pair_key, entries in sorted(db.get("models", {}).items()):
        release_entries = [e for e in entries if e.get("releaseStatus") == "Release"]
        if not release_entries:
            continue
        chosen = None
        for arch in ARCH_PREFERENCE:
            matches = [e for e in release_entries if e.get("architecture") == arch]
            if matches:
                chosen = matches[0]
                break
        selected[pair_key] = chosen or release_entries[0]
    return selected


def measure_all_languages(db_url: str = DEFAULT_DB_URL) -> dict[str, Any]:
    with urllib.request.urlopen(db_url, timeout=60) as resp:
        db = json.loads(resp.read().decode("utf-8"))
    base_url = db["baseUrl"].rstrip("/")
    selected = select_release_models(db)

    work: list[tuple[str, bool, str, str, int]] = []
    langs: set[str] = set()
    unified_pairs = 0
    for pair_key, entry in selected.items():
        langs.add(entry["sourceLanguage"])
        langs.add(entry["targetLanguage"])
        files = entry.get("files", {})
        is_unified = set(files.keys()) == {"model", "lexicalShortlist", "vocab"}
        if is_unified:
            unified_pairs += 1
        for kind, meta in files.items():
            url = f"{base_url}/{meta['path'].lstrip('/')}"
            work.append((pair_key, is_unified, kind, url, int(meta.get("uncompressedSize", 0))))

    def head_item(item: tuple[str, bool, str, str, int]) -> tuple[bool, int, int]:
        _, is_unified, _, url, uncomp = item
        req = urllib.request.Request(url, method="HEAD")
        with urllib.request.urlopen(req, timeout=30) as r:
            return is_unified, int(r.headers.get("Content-Length", "0")), uncomp

    all_comp = 0
    unified_comp = 0
    model_uncomp = 0
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        for is_unified, cl, uncomp in pool.map(head_item, work):
            all_comp += cl
            model_uncomp += uncomp
            if is_unified:
                unified_comp += cl

    return {
        "generated": db.get("generated", ""),
        "release_pairs": len(selected),
        "unified_3file_pairs": unified_pairs,
        "languages": len(langs),
        "all_compressed_bytes": all_comp,
        "unified_compressed_bytes": unified_comp,
        "model_only_uncompressed_bytes": model_uncomp,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Package and sign translation models.")
    parser.add_argument("--new-key", type=Path, help="Create a new Ed25519 private key outside the repo (mode 0600) and print only the public key.")
    parser.add_argument("--key", type=Path, help="Path to existing Ed25519 private key file.")
    parser.add_argument("--ephemeral-key", action="store_true", help="Generate a throwaway in-memory key for tests.")
    parser.add_argument("--from-dir", type=Path, help="Local directory containing models-<pair>-*/ folders.")
    parser.add_argument("--sha256sums", type=Path, help="Optional SHA256SUMS.txt file to verify local model hashes against.")
    parser.add_argument("--out", type=Path, help="Destination upload directory (must be outside the repo).")
    parser.add_argument("--pairs", help="Comma-separated 4-letter pairs to include (e.g. fren,deen,ende).")
    parser.add_argument("--serial", type=int, default=1, help="Monotonically increasing signed manifest serial (>= 1).")
    parser.add_argument("--version", default="1.0.0", help="Model pack version tag for local packing.")
    parser.add_argument("--measure-all", action="store_true", help="Print total hosting size across all Release languages from the public model index.")
    parser.add_argument("--db-url", default=DEFAULT_DB_URL, help="Public model database URL for --measure-all.")
    args = parser.parse_args(argv)

    if args.new_key:
        pub_b64 = create_key_file(args.new_key)
        print(pub_b64)
        return 0

    if args.measure_all:
        stats = measure_all_languages(args.db_url)
        mib = 1024 * 1024
        gib = 1024 * 1024 * 1024
        print(
            f"All Release languages ({stats['languages']} languages, "
            f"{stats['release_pairs']} pairs, generated {stats['generated']}):"
        )
        print(
            f"  Total compressed hosting size (all {stats['release_pairs']} pairs): "
            f"{stats['all_compressed_bytes']:,} bytes "
            f"({stats['all_compressed_bytes'] / mib:.2f} MiB / "
            f"{stats['all_compressed_bytes'] / gib:.2f} GiB)"
        )
        print(
            f"  Unified 3-file pairs ({stats['unified_3file_pairs']} pairs): "
            f"{stats['unified_compressed_bytes']:,} bytes "
            f"({stats['unified_compressed_bytes'] / mib:.2f} MiB / "
            f"{stats['unified_compressed_bytes'] / gib:.2f} GiB)"
        )
        return 0

    if not args.from_dir or not args.out:
        parser.error("Specify --new-key, --measure-all, or both --from-dir and --out.")
    if _is_inside_repo(args.out):
        raise SystemExit(f"Refusing to write packed models inside the repository: {args.out}")
    if bool(args.key) == bool(args.ephemeral_key):
        parser.error("Specify exactly one of --key or --ephemeral-key.")

    if args.ephemeral_key:
        priv_raw, _ = generate_ed25519_keypair()
    else:
        priv_raw, _ = load_key_file(args.key)

    pairs_filter = (
        {p.strip().lower() for p in args.pairs.split(",") if p.strip()}
        if args.pairs
        else None
    )
    summary = pack_local_dir(
        args.from_dir,
        args.out,
        priv_raw,
        serial=args.serial,
        version=args.version,
        sha256sums_path=args.sha256sums,
        pairs_filter=pairs_filter,
    )
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
