#!/usr/bin/env bash
set -euo pipefail

archive="${1:?usage: verify-linux-package.sh <archive> <version>}"
version="${2:?usage: verify-linux-package.sh <archive> <version>}"
top="steadfastpdf-${version}"

test -s "$archive"

entries=$(tar -tJf "$archive")
while IFS= read -r entry; do
  case "$entry" in
    "$top/"*) ;;
    *) echo "Unexpected archive path: $entry" >&2; exit 1 ;;
  esac
  case "/$entry" in
    */../*|*/./*) echo "Unsafe archive path: $entry" >&2; exit 1 ;;
  esac
done <<< "$entries"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xJf "$archive" -C "$tmp"
root="$tmp/$top"

exe="$root/usr/bin/steadfastpdf"
alias="$root/usr/bin/SteadfastPDF"
test -s "$exe" && test -x "$exe"
test -L "$alias"
test "$(readlink "$alias")" = "steadfastpdf"

for path in \
  usr/share/applications/steadfastpdf.desktop \
  usr/share/mime/packages/steadfastpdf.xml \
  usr/share/doc/steadfastpdf/copyright \
  usr/share/steadfastpdf/package.txt \
  usr/share/icons/hicolor/16x16/apps/steadfastpdf.png \
  usr/share/icons/hicolor/24x24/apps/steadfastpdf.png \
  usr/share/icons/hicolor/32x32/apps/steadfastpdf.png \
  usr/share/icons/hicolor/48x48/apps/steadfastpdf.png \
  usr/share/icons/hicolor/64x64/apps/steadfastpdf.png \
  usr/share/icons/hicolor/128x128/apps/steadfastpdf.png \
  usr/share/icons/hicolor/256x256/apps/steadfastpdf.png; do
  test -s "$root/$path" || { echo "Missing or empty package file: $path" >&2; exit 1; }
done

grep -qx 'Kind: tar' "$root/usr/share/steadfastpdf/package.txt"
grep -qx 'Key: tar-x86_64' "$root/usr/share/steadfastpdf/package.txt"

if ldd "$exe" | grep -q 'not found'; then
  echo "Packaged executable has unresolved shared libraries" >&2
  exit 1
fi

isa=$(readelf -n "$exe" | grep 'ISA needed' || true)
echo "ISA requirement: ${isa:-baseline x86-64}"
if echo "$isa" | grep -q 'x86-64-v[234]'; then
  echo "Packaged executable requires a newer x86-64 ISA level" >&2
  exit 1
fi

echo "Verified Linux x86_64 package: $archive"
du -h "$archive"
