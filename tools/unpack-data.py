"""Extract Android Gangstar Miami Vindication v1.0.6 data from a ZIP."""

import argparse
import hashlib
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import zipfile


REFERENCE_FILES = {
    "Missions.gmap": (3486, "5d9e2ce371a6e8449052c6295aef84ab6d10aa9beec9e39f4094bb3edc0a4f58"),
    "allscripts_pyarray.bin": (322306, "e932350c5108bda654a8238d6eb0608cfe6103ed4ed488e1a697392a36855b7f"),
    "miami.bdae": (18246972, "2c7379d255b86cf0784c509824190f177140ae8c2eecf5c8ea6ca85103329924"),
}

REQUIRED = {
    "miami.bdae", "miami_lod.bdae", "char_main_character.bdae", "char_all.tga",
    "props_alpha_02.tga", "anim_ingame.bdae", "collectibles.gmap", "sidemission.gmap",
} | REFERENCE_FILES.keys()


def extract(archive: Path, output: Path) -> None:
    with zipfile.ZipFile(archive) as bundle:
        entries = bundle.infolist()
        if len(entries) > 40000:
            raise ValueError("ZIP contains too many entries")
        parents: dict[tuple[str, ...], dict[str, zipfile.ZipInfo]] = {}
        for entry in entries:
            name = entry.orig_filename
            parts = name.rstrip("/").split("/")
            if (
                not name or "\\" in name or "\x00" in name or any(
                    not part or part in (".", "..") or ":" in part for part in parts
                )
            ):
                raise ValueError("ZIP contains an invalid path")
            if stat.S_ISLNK(entry.external_attr >> 16) or (entry.flag_bits & 1):
                raise ValueError("ZIP contains a symbolic link or encrypted entry")
            if entry.is_dir() or "__MACOSX" in parts:
                continue
            location = PurePosixPath(*parts)
            if location.suffix.lower() == ".apk" or location.name == "AndroidManifest.xml":
                raise ValueError("Choose the Android data ZIP without an APK")
            directory = parents.setdefault(location.parts[:-1], {})
            if location.name in directory:
                raise ValueError("ZIP contains duplicate paths")
            directory[location.name] = entry

        candidates = [assets for assets in parents.values() if REQUIRED <= assets.keys()]
        if len(candidates) != 1:
            raise ValueError("ZIP must contain one complete Android v1.0.6 Gangstar2 data directory")
        assets = candidates[0]
        if sum(entry.file_size for entry in assets.values()) > 4 * 1024**3:
            raise ValueError("Unpacked data exceeds 4 GiB")
        for name, (size, digest) in REFERENCE_FILES.items():
            entry = assets[name]
            if entry.file_size != size:
                raise ValueError(f"{name} does not match the Android v1.0.6 reference data")
            with bundle.open(entry) as source:
                if hashlib.file_digest(source, "sha256").hexdigest() != digest:
                    raise ValueError(f"{name} does not match the Android v1.0.6 reference data")
        output.mkdir(parents=True, exist_ok=False)
        copied = 0
        for name, entry in assets.items():
            if (not re.fullmatch(r"[A-Za-z0-9_.()+ -]{1,160}", name)
                    or name.startswith(".") or name.casefold() == "campaign.json"):
                continue
            with bundle.open(entry) as source, (output / name).open("xb") as target:
                shutil.copyfileobj(source, target, length=1024**2)
            copied += 1
        print(f"Validated Android v1.0.6 reference data; extracted {copied} files")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        extract(args.archive, args.output)
    except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"Data ZIP: {exc}\n")
