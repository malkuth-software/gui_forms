#!/usr/bin/env python3
"""Check that a built GUI.Forms program carries its application identity.

GUI.Forms application identity (cmake/GUIFormsApplicationIdentity.cmake)
puts a program's icon, name, version, vendor and identifier where each OS
reads them. This checks the result where a build or package makes it:

  windows EXE... [--readobj PATH]
      Each Windows image's resources, read by llvm-readobj --coff-resources:
      an ICON group 1 (RT_GROUP_ICON) over at least one ICON, VERSIONINFO
      and the application manifest (RT_MANIFEST). The image is what
      Explorer, the taskbar and the window class read the icon from.
  macos BUNDLE... [--id ID]
      Each bundle's Contents/Info.plist: CFBundleIconFile naming an .icns
      that Contents/Resources holds and that reads as an icns file with the
      128 and 256 pixel entries; CFBundleIdentifier (ID when given) and the
      two versions.
  linux PREFIX --id ID
      An install prefix (or the build's staged tree): share/applications/
      ID.desktop with Type, Name, Exec and Icon=ID, and share/icons/hicolor/
      <n>x<n>/apps/ID.png PNG files of 16, 32, 48, 64, 128 and 256 pixels.
  ico FILE... / icns FILE...
      The containers alone.

Exit status 0 when every check passes, 1 with one line per failure, 2 for
bad arguments. Standard library only.
"""

from __future__ import annotations

import argparse
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HICOLOR_SIDES: tuple[int, ...] = (16, 32, 48, 64, 128, 256)
ICNS_REQUIRED: tuple[bytes, ...] = (b'ic07', b'ic08')
PNG_SIGNATURE: bytes = b'\x89PNG\r\n\x1a\n'
IDENTIFIER: re.Pattern[str] = re.compile(r'^[A-Za-z][A-Za-z0-9_-]*(\.[A-Za-z0-9_][A-Za-z0-9_-]*)+$')
# llvm-readobj's lines: "Type: GROUP_ICON (ID 14) [" and "Name: (ID 1) [".
TYPE_LINE: re.Pattern[str] = re.compile(r'^\s*Type:.*\(ID (\d+)\)')
NAME_LINE: re.Pattern[str] = re.compile(r'^\s*Name:.*\(ID (\d+)\)')
RT_ICON: int = 3
RT_GROUP_ICON: int = 14
RT_VERSION: int = 16
RT_MANIFEST: int = 24


def png_side(data: bytes) -> tuple[int, int] | None:
    """A PNG file's width and height from its IHDR, or None when it is not one."""
    if len(data) < 24 or not data.startswith(PNG_SIGNATURE) or data[12:16] != b'IHDR':
        return None
    width: int
    height: int
    width, height = struct.unpack('>II', data[16:24])
    return (width, height)


def ico_findings(path: Path) -> list[str]:
    """What is wrong with a Windows .ico file: a header, entries inside it, a 256-pixel entry."""
    findings: list[str] = []
    data: bytes = path.read_bytes()
    if len(data) < 6:
        return [f'{path}: not an icon file']
    reserved: int
    kind: int
    count: int
    reserved, kind, count = struct.unpack('<HHH', data[:6])
    if reserved != 0 or kind != 1 or count == 0 or len(data) < 6 + 16 * count:
        return [f'{path}: not an icon file (header {reserved}, {kind}, {count})']
    sides: list[int] = []
    index: int
    for index in range(count):
        width: int
        size: int
        offset: int
        width, _height, _colours, _reserved, _planes, _bits, size, offset = struct.unpack(
            '<BBBBHHII', data[6 + 16 * index:22 + 16 * index])
        side: int = width or 256
        if offset + size > len(data) or size == 0:
            findings.append(f'{path}: entry {index} ({side} pixels) lies outside the file')
            continue
        image: bytes = data[offset:offset + size]
        dimensions: tuple[int, int] | None = png_side(image)
        if dimensions is None and (len(image) < 40 or struct.unpack('<I', image[:4])[0] != 40):
            findings.append(f'{path}: entry {index} ({side} pixels) is neither a PNG file nor a DIB')
        elif dimensions is not None and dimensions != (side, side):
            findings.append(f'{path}: entry {index} says {side} pixels and holds {dimensions}')
        sides.append(side)
    for wanted in (16, 32, 48, 256):
        if wanted not in sides:
            findings.append(f'{path}: no {wanted}-pixel entry')
    return findings


def icns_findings(path: Path) -> list[str]:
    """What is wrong with a macOS .icns file: its length, its entries, the 128 and 256 pixel ones."""
    data: bytes = path.read_bytes()
    if len(data) < 8 or data[:4] != b'icns':
        return [f'{path}: not an icns file']
    total: int = struct.unpack('>I', data[4:8])[0]
    if total != len(data):
        return [f'{path}: says {total} bytes and holds {len(data)}']
    findings: list[str] = []
    kinds: list[bytes] = []
    at: int = 8
    while at < len(data):
        if at + 8 > len(data):
            findings.append(f'{path}: a truncated entry at byte {at}')
            break
        kind: bytes = data[at:at + 4]
        length: int = struct.unpack('>I', data[at + 4:at + 8])[0]
        if length < 8 or at + length > len(data):
            findings.append(f'{path}: entry {kind!r} at byte {at} lies outside the file')
            break
        kinds.append(kind)
        at += length
    for wanted in ICNS_REQUIRED:
        if wanted not in kinds:
            findings.append(f'{path}: no {wanted.decode()} entry')
    return findings


def find_readobj(given: str) -> str:
    """llvm-readobj: as given, on PATH, or beside clang on PATH."""
    if given:
        return given
    found: str | None = shutil.which('llvm-readobj')
    if found:
        return found
    clang: str | None = shutil.which('clang')
    if clang:
        beside: Path = Path(clang).parent / ('llvm-readobj' + ('.exe' if os.name == 'nt' else ''))
        if beside.is_file():
            return str(beside)
    return ''


def resource_names(listing: str) -> set[tuple[int, int]]:
    """The (type, name) pairs of numbered resources in llvm-readobj --coff-resources output."""
    pairs: set[tuple[int, int]] = set()
    current: int | None = None
    line: str
    for line in listing.splitlines():
        typed: re.Match[str] | None = TYPE_LINE.match(line)
        if typed is not None:
            current = int(typed.group(1))
            continue
        named: re.Match[str] | None = NAME_LINE.match(line)
        if named is not None and current is not None:
            pairs.add((current, int(named.group(1))))
    return pairs


def windows_findings(images: list[Path], readobj: str) -> list[str]:
    tool: str = find_readobj(readobj)
    if not tool:
        return ['windows: no llvm-readobj (give --readobj)']
    findings: list[str] = []
    image: Path
    for image in images:
        if not image.is_file():
            findings.append(f'{image}: does not exist')
            continue
        result: subprocess.CompletedProcess[str] = subprocess.run(
            [tool, '--coff-resources', str(image)], capture_output=True, text=True, check=False)
        if result.returncode != 0:
            findings.append(f'{image}: llvm-readobj failed: {result.stderr.strip()}')
            continue
        pairs: set[tuple[int, int]] = resource_names(result.stdout)
        types: set[int] = {pair[0] for pair in pairs}
        if (RT_GROUP_ICON, 1) not in pairs:
            findings.append(f'{image}: no ICON group 1 (RT_GROUP_ICON): Explorer and the window class show '
                            'the generic icon')
        if RT_ICON not in types:
            findings.append(f'{image}: no ICON images (RT_ICON)')
        if RT_VERSION not in types:
            findings.append(f'{image}: no VERSIONINFO (RT_VERSION)')
        if (RT_MANIFEST, 1) not in pairs:
            findings.append(f'{image}: no application manifest (RT_MANIFEST 1)')
    return findings


def macos_findings(bundles: list[Path], identifier: str) -> list[str]:
    findings: list[str] = []
    bundle: Path
    for bundle in bundles:
        info_path: Path = bundle / 'Contents' / 'Info.plist'
        if not info_path.is_file():
            findings.append(f'{bundle}: no Contents/Info.plist')
            continue
        with info_path.open('rb') as stream:
            info: dict[str, object] = plistlib.load(stream)
        icon: object = info.get('CFBundleIconFile', '')
        if not isinstance(icon, str) or not icon:
            findings.append(f'{bundle}: Info.plist names no CFBundleIconFile')
        else:
            name: str = icon if icon.endswith('.icns') else icon + '.icns'
            icns: Path = bundle / 'Contents' / 'Resources' / name
            if not icns.is_file():
                findings.append(f'{bundle}: Info.plist names {icon}, which Contents/Resources does not hold')
            else:
                findings.extend(icns_findings(icns))
        bundle_id: object = info.get('CFBundleIdentifier', '')
        if not isinstance(bundle_id, str) or IDENTIFIER.match(bundle_id) is None:
            findings.append(f'{bundle}: CFBundleIdentifier {bundle_id!r} is not a reverse-DNS identifier')
        elif identifier and bundle_id != identifier:
            findings.append(f'{bundle}: CFBundleIdentifier is {bundle_id}, not {identifier}')
        for key in ('CFBundleShortVersionString', 'CFBundleVersion', 'CFBundleName'):
            value: object = info.get(key, '')
            if not isinstance(value, str) or not value:
                findings.append(f'{bundle}: Info.plist has no {key}')
    return findings


def desktop_entries(path: Path) -> dict[str, str]:
    """The [Desktop Entry] group's keys and values."""
    entries: dict[str, str] = {}
    inside: bool = False
    line: str
    for line in path.read_text(encoding='utf-8').splitlines():
        stripped: str = line.strip()
        if stripped.startswith('['):
            inside = stripped == '[Desktop Entry]'
            continue
        if inside and '=' in stripped and not stripped.startswith('#'):
            key: str
            value: str
            key, value = stripped.split('=', 1)
            entries[key.strip()] = value.strip()
    return entries


def linux_findings(prefix: Path, identifier: str) -> list[str]:
    findings: list[str] = []
    desktop: Path = prefix / 'share' / 'applications' / (identifier + '.desktop')
    if not desktop.is_file():
        findings.append(f'{prefix}: no share/applications/{identifier}.desktop')
    else:
        entries: dict[str, str] = desktop_entries(desktop)
        if entries.get('Type', '') != 'Application':
            findings.append(f'{desktop}: Type is not Application')
        for key in ('Name', 'Exec'):
            if not entries.get(key, ''):
                findings.append(f'{desktop}: no {key}')
        if entries.get('Icon', '') != identifier:
            findings.append(f'{desktop}: Icon is {entries.get("Icon", "")!r}, not {identifier}')
    side: int
    for side in HICOLOR_SIDES:
        icon: Path = prefix / 'share' / 'icons' / 'hicolor' / f'{side}x{side}' / 'apps' / (identifier + '.png')
        if not icon.is_file():
            findings.append(f'{prefix}: no {icon.relative_to(prefix).as_posix()}')
            continue
        dimensions: tuple[int, int] | None = png_side(icon.read_bytes())
        if dimensions != (side, side):
            findings.append(f'{icon}: is {dimensions}, not a {side}-pixel PNG file')
    return findings


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    windows = commands.add_parser('windows')
    windows.add_argument('images', nargs='+', type=Path)
    windows.add_argument('--readobj', default='')
    macos = commands.add_parser('macos')
    macos.add_argument('bundles', nargs='+', type=Path)
    macos.add_argument('--id', default='')
    linux = commands.add_parser('linux')
    linux.add_argument('prefix', type=Path)
    linux.add_argument('--id', required=True)
    ico = commands.add_parser('ico')
    ico.add_argument('files', nargs='+', type=Path)
    icns = commands.add_parser('icns')
    icns.add_argument('files', nargs='+', type=Path)
    given: argparse.Namespace = parser.parse_args(arguments)
    findings: list[str] = []
    if given.command == 'windows':
        findings = windows_findings(given.images, given.readobj)
    elif given.command == 'macos':
        findings = macos_findings(given.bundles, given.id)
    elif given.command == 'linux':
        findings = linux_findings(given.prefix, given.id)
    elif given.command == 'ico':
        path: Path
        for path in given.files:
            findings.extend(ico_findings(path))
    else:
        for path in given.files:
            findings.extend(icns_findings(path))
    finding: str
    for finding in findings:
        print('application identity: ' + finding, file=sys.stderr)
    if findings:
        return 1
    print(f'application identity ({given.command}): ok')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
