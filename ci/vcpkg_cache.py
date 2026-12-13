#!/usr/bin/env python3
"""vcpkg binary-cache stabilization and manifest-hash install gating for FluxRTC."""

from __future__ import annotations

import hashlib
from pathlib import Path
from typing import Mapping, MutableMapping, Optional, Sequence, Tuple

MANIFEST_HASH_FILENAME = ".fluxrtc_vcpkg_manifest_hash"

_FALSEY_ENV_VALUES = frozenset({"0", "false", "no", "off"})


def apply_stable_vcpkg_env(env: MutableMapping[str, str]) -> bool:
    """Optionally pin vcpkg to its own downloaded tool binaries on CI."""
    use_host = env.get("FLUXRTC_VCPKG_USE_HOST_BINARIES", "").strip().lower()
    if use_host and use_host not in _FALSEY_ENV_VALUES:
        env.pop("VCPKG_FORCE_DOWNLOADED_BINARIES", None)
        return False

    explicit = env.get("VCPKG_FORCE_DOWNLOADED_BINARIES")
    if explicit is not None:
        normalized = explicit.strip().lower()
        if not normalized or normalized in _FALSEY_ENV_VALUES:
            env.pop("VCPKG_FORCE_DOWNLOADED_BINARIES", None)
            return False
        return True

    pin_tools = env.get("FLUXRTC_VCPKG_PIN_TOOLS", "").strip().lower()
    is_ci = any(
        env.get(key, "").strip().lower() not in ("", *_FALSEY_ENV_VALUES)
        for key in ("CI", "GITHUB_ACTIONS")
    )
    if is_ci or (pin_tools and pin_tools not in _FALSEY_ENV_VALUES):
        env["VCPKG_FORCE_DOWNLOADED_BINARIES"] = "1"
        return True

    return False


def _hash_file_into(hasher: "hashlib._Hash", label: str, path: Path) -> None:
    hasher.update(f"file:{label}\n".encode("utf-8"))
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            hasher.update(chunk)
    hasher.update(b"\0")


def _hash_directory_into(hasher: "hashlib._Hash", prefix: str, directory: Path) -> None:
    if not directory.is_dir():
        hasher.update(f"missing_dir:{prefix}\n".encode("utf-8"))
        return
    files = sorted(
        (
            p
            for p in directory.rglob("*")
            if p.is_file() and "__pycache__" not in p.parts and p.name != ".DS_Store"
        ),
        key=lambda p: p.relative_to(directory).as_posix(),
    )
    for path in files:
        rel = path.relative_to(directory).as_posix()
        _hash_file_into(hasher, f"{prefix}/{rel}", path)


def compute_vcpkg_manifest_fingerprint(
    *,
    manifest_dir: Path,
    features: Sequence[str],
    triplet: str,
    host_triplet: str = "",
    overlays: Sequence[Path] = (),
    vcpkg_root: Optional[Path] = None,
    env: Optional[Mapping[str, str]] = None,
) -> str:
    """Compute a deterministic SHA-256 fingerprint of all vcpkg manifest inputs."""
    hasher = hashlib.sha256()
    force_downloaded = "1" if (env or {}).get("VCPKG_FORCE_DOWNLOADED_BINARIES") else "0"
    hasher.update(
        f"triplet={triplet}\nhost_triplet={host_triplet}\n"
        f"features={','.join(sorted(features))}\n"
        f"force_downloaded={force_downloaded}\n".encode("utf-8")
    )

    for filename in ("vcpkg.json", "vcpkg-configuration.json"):
        cand = manifest_dir / filename
        if cand.is_file():
            _hash_file_into(hasher, filename, cand)

    for idx, overlay in enumerate(overlays):
        overlay_path = Path(overlay)
        _hash_directory_into(hasher, f"overlay_{idx}_{overlay_path.name}", overlay_path)

    if vcpkg_root is not None:
        tools_json = Path(vcpkg_root) / "scripts" / "vcpkg-tools.json"
        if tools_json.is_file():
            _hash_file_into(hasher, "vcpkg-tools.json", tools_json)

    return hasher.hexdigest()


def resolve_vcpkg_manifest_install(
    *,
    vcpkg_installed_dir: Path,
    manifest_hash: str,
    skip_vcpkg: bool,
    rebuild_vcpkg: bool = False,
) -> Tuple[bool, str, Optional[str]]:
    """Decide whether VCPKG_MANIFEST_INSTALL should be ON or OFF."""
    stamp_file = vcpkg_installed_dir / MANIFEST_HASH_FILENAME
    status_file = vcpkg_installed_dir / "vcpkg" / "status"
    recorded_hash = ""
    if stamp_file.is_file():
        recorded_hash = stamp_file.read_text(encoding="utf-8", errors="replace").strip()

    if rebuild_vcpkg:
        return True, "rebuild-vcpkg", None

    if skip_vcpkg:
        warning: Optional[str] = None
        if not status_file.is_file():
            warning = (
                f"--skip-vcpkg requested, but {status_file} is missing; "
                "dependencies may be incomplete."
            )
        elif recorded_hash and recorded_hash != manifest_hash:
            warning = (
                "vcpkg.json or features changed since last install "
                f"(recorded={recorded_hash[:12]}, current={manifest_hash[:12]}), "
                "but --skip-vcpkg was passed."
            )
        return False, "skip-vcpkg", warning

    if status_file.is_file() and recorded_hash == manifest_hash:
        return False, "unchanged", None

    return True, "changed", None


def record_vcpkg_manifest_hash(vcpkg_installed_dir: Path, manifest_hash: str) -> None:
    """Persist the manifest fingerprint after a successful vcpkg install."""
    if not vcpkg_installed_dir.is_dir():
        return
    stamp_file = vcpkg_installed_dir / MANIFEST_HASH_FILENAME
    stamp_file.write_text(manifest_hash + "\n", encoding="utf-8")
