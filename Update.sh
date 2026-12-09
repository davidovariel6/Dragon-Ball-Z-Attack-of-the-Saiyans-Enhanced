#!/bin/sh
# Linux / Steam Deck updater, started by the game's update window:  sh Update.sh <tag> <project folder>
# Downloads release <tag>, keeps the old source in update/previous/<old version>, builds the game again from rom/game.nds and starts it.
set -e
TAG="$1"; DEST="${2:-$(cd "$(dirname "$0")" && pwd)}"
REPO="mogelpeter/Dragon-Ball-Z-Attack-of-the-Saiyans-Enhanced"
[ -n "$TAG" ] || { echo "usage: sh Update.sh <tag> [project folder]"; exit 1; }
cd "$DEST"
[ -f rom/game.nds ] || { echo "rom/game.nds is missing: run Install.sh first"; exit 1; }
sleep 2
VER="${TAG#v}"; OLD="$(cat VERSION 2>/dev/null || echo unknown)"; TMP="$(mktemp -d)"
echo "== Downloading $TAG"
curl -fL "https://github.com/$REPO/releases/download/$TAG/release-$VER.zip" -o "$TMP/r.zip" || curl -fL "https://github.com/$REPO/archive/refs/tags/$TAG.zip" -o "$TMP/r.zip"
unzip -q "$TMP/r.zip" -d "$TMP/x"
SRC="$TMP/x"; [ -f "$SRC/VERSION" ] || SRC="$(find "$TMP/x" -maxdepth 2 -name VERSION -exec dirname {} \; | head -n1)"
[ -f "$SRC/src/app/front.c" ] || { echo "not a release of this project"; exit 1; }
PARTS="Install.bat Install.sh Update.bat Update.sh LICENSE NOTICE VERSION README.md Cargo.toml Cargo.lock .gitattributes installer scripts src tools docs release"
mkdir -p "update/previous/$OLD"
for p in $PARTS; do [ -e "$p" ] && cp -a "$p" "update/previous/$OLD/"; done
for p in $PARTS; do [ -e "$SRC/$p" ] && { rm -rf "$p"; cp -a "$SRC/$p" "$p"; }; done
rm -rf "$TMP"
echo "== Building"
sh Install.sh rom/game.nds
[ -x game/dbz ] && (cd game && nohup ./dbz >/dev/null 2>&1 &)
