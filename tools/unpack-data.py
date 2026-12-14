"""Extract a single game data directory from a user-provided ZIP."""

import argparse
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import zipfile


REQUIRED = {
    "miami.bdae", "miami_lod.bdae", "char_main_character.bdae", "char_all.tga",
    "props_alpha_02.tga", "anim_ingame.bdae", "collectibles.gmap", "sidemission.gmap",
}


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
            directory = parents.setdefault(location.parts[:-1], {})
            if location.name in directory:
                raise ValueError("ZIP contains duplicate paths")
            directory[location.name] = entry

        candidates = [assets for assets in parents.values() if REQUIRED <= assets.keys()]
        if len(candidates) != 1:
            raise ValueError("ZIP must contain one extracted Gangstar2 data directory")
        assets = candidates[0]
        if sum(entry.file_size for entry in assets.values()) > 4 * 1024**3:
            raise ValueError("Unpacked data exceeds 4 GiB")
        output.mkdir(parents=True, exist_ok=False)
        for name, entry in assets.items():
            if not re.fullmatch(r"[A-Za-z0-9_.()+ -]{1,160}", name) or name.startswith("."):
                continue
            with bundle.open(entry) as source, (output / name).open("xb") as target:
                shutil.copyfileobj(source, target, length=1024**2)
        print(f"Validated data directory with {len(assets)} files")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        extract(args.archive, args.output)
    except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"Data ZIP: {exc}\n")
