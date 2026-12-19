#!/usr/bin/env bash
set -euo pipefail

recipe=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(git -C "$recipe" rev-parse --show-toplevel)
ref=${1:-HEAD}
commit=$(git -C "$repo" rev-parse --verify "$ref^{commit}")
tag=$(git -C "$repo" describe --tags --exact-match --match 'v[0-9]*' "$commit" 2>/dev/null || true)
if [[ $tag =~ ^v[0-9]+(\.[0-9]+)+$ ]]; then
  version=${tag#v}
else
  base=$(git -C "$repo" describe --tags --abbrev=0 --match 'v[0-9]*' "$commit" 2>/dev/null || true)
  count=$(git -C "$repo" rev-list --count "$commit")
  version="${base#v}"
  version="${version//-/.}"
  version="${version:-0}.r$count.g${commit:0:8}"
fi

export PKGDEST=$(realpath -m -- "${PKGDEST:-$PWD}")
mkdir -p -- "$PKGDEST"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp -- "$recipe/PKGBUILD" "$work/"
archive="taller-m2-$version.tar.gz"
git -C "$repo" archive --format=tar.gz --prefix="taller-m2-$version/" "$commit" > "$work/$archive"
checksum=$(sha256sum "$work/$archive")
export TALLER_M2_PKGVER="$version" TALLER_M2_SOURCE_SHA256="${checksum%% *}"
export SOURCE_DATE_EPOCH=$(git -C "$repo" show -s --format=%ct "$commit")
cd -- "$work"
makepkg --noconfirm
