#!/bin/sh
# Fetch the sunrise's samples into DIRECTORY/vsco and DIRECTORY/iowa and check
# each file against its pinned SHA-256.
#   VSCO 2 Community Edition (CC0), SFZ branch at a fixed commit:
#     https://github.com/sgossner/VSCO-2-CE
#   University of Iowa Electronic Music Studios, Musical Instrument Samples
#   (free to use for any project, without restrictions):
#     https://theremin.music.uiowa.edu/MIS.html
set -eu

dest=${1:?usage: fetch_assets.sh DIRECTORY}
here=$(cd "$(dirname "$0")" && pwd)
VSCO=https://raw.githubusercontent.com/sgossner/VSCO-2-CE/6dd651d55dde97fd4028699be9d4481f26917891
IOWA='https://theremin.music.uiowa.edu/sound%20files'

digest() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | awk '{print $1}';
    else shasum -a 256 "$1" | awk '{print $1}'; fi
}

# fetch FILE URL SHA256
fetch() {
    file=$1 url=$2 expected=$3
    [ -f "$file" ] && [ "$(digest "$file")" = "$expected" ] && return
    mkdir -p "$(dirname "$file")"
    curl -fsSL --retry 3 -o "$file.part" "$url"
    actual=$(digest "$file.part")
    [ "$actual" = "$expected" ] || { printf '%s: expected %s, got %s\n' "$file" "$expected" "$actual" >&2; exit 1; }
    mv "$file.part" "$file"
    count=$((count + 1))
}

urlpath() { printf '%s' "$1" | sed -e 's/%/%25/g' -e 's/ /%20/g' -e 's/#/%23/g'; }

count=0
while read -r sum path; do
    fetch "$dest/vsco/$path" "$VSCO/$(urlpath "$path")" "$sum"
done < "$here/vsco_samples.sha256"
while read -r sum path; do
    fetch "$dest/iowa/${path##*/}" "$IOWA/$(urlpath "$path")" "$sum"
done < "$here/iowa_sources.sha256"
printf 'fetched %s files; %s VSCO and %s Iowa sources verified\n' "$count" \
    "$(wc -l < "$here/vsco_samples.sha256" | tr -d ' ')" "$(wc -l < "$here/iowa_sources.sha256" | tr -d ' ')"
