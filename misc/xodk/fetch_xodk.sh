#!/bin/sh
# Fetches the XODK release the Makefile pins, checks its SHA-256 and unpacks it: fetch_xodk.sh URL SHA256 DIR [ZIP]
# (ZIP, a copy you already have, is used instead of downloading).
set -e
url=$1 sha=$2 dir=$3 have=$4
zip=$dir/$(basename "$url")
mkdir -p "$dir"
if [ -n "$have" ]; then cp "$have" "$zip"
elif [ ! -f "$zip" ]; then
    echo "XODK: downloading $url" >&2
    curl -fsSL --connect-timeout 20 --max-time 600 -o "$zip.part" "$url" && mv "$zip.part" "$zip" \
        || { rm -f "$zip.part"; echo "XODK: could not download it; run make XODK_ZIP=FILE" >&2; exit 1; }
fi
echo "$sha  $zip" | sha256sum -c --quiet - >&2 \
    || { rm -f "$zip"; echo "XODK: the zip's SHA-256 does not match; deleted it" >&2; exit 1; }
rm -rf "$dir/$(basename "$zip" .zip)"
(cd "$dir" && unzip -q "$(basename "$zip")")
echo "XODK is in $dir/$(basename "$zip" .zip)/xodk" >&2
