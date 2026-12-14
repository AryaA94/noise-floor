#!/usr/bin/env bash
# Builds the browser version: the C++ game core compiled to WebAssembly,
# inlined into one self-contained HTML file.
#
#   web/dist/index.html     full document, what GitHub Pages serves
#   web/dist/fragment.html  the same page without <!doctype>/charset/viewport,
#                           for hosts that wrap the page themselves
#
# Needs Emscripten's em++ on PATH:
#   git clone https://github.com/emscripten-core/emsdk.git
#   cd emsdk && ./emsdk install latest && ./emsdk activate latest
#   source ./emsdk_env.sh
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(dirname "$here")"
build="$here/_wasm_build"
mkdir -p "$build" "$here/dist"

# SINGLE_FILE puts the .wasm (and the embedded banks) inside the .js, so
# the page needs no other files and works from file:// too.
# SINGLE_FILE_BINARY_ENCODE=0 keeps that as base64: the newer default packs
# raw bytes (NULs included) into a string, which an HTML parser rewrites.
em++ -std=c++20 -O2 -Wall -Wextra \
  -I "$root/include" \
  "$root"/src/*.cpp "$here/bindings.cpp" \
  -lembind \
  -sMODULARIZE=1 -sEXPORT_NAME=createNoiseFloor \
  -sSINGLE_FILE=1 -sSINGLE_FILE_BINARY_ENCODE=0 -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web \
  --embed-file "$root/banks@/banks" \
  -o "$build/noisefloor.js"

# An inline <script> ends at the first "</script", and the HTML parser
# replaces NUL bytes, so check the generated code has neither.
if grep -qi '</script' "$build/noisefloor.js"; then
  echo "generated JS contains </script; can't inline it" >&2
  exit 1
fi
if LC_ALL=C grep -qP '\x00' "$build/noisefloor.js"; then
  echo "generated JS contains NUL bytes; can't inline it" >&2
  exit 1
fi

{
  cat "$here/page.html"
  echo '<script>'
  cat "$build/noisefloor.js"
  echo '</script>'
  echo '<script>'
  cat "$here/app.js"
  echo '</script>'
} > "$here/dist/fragment.html"

{
  echo '<!doctype html>'
  echo '<html lang="en">'
  echo '<meta charset="utf-8">'
  echo '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">'
  cat "$here/dist/fragment.html"
  echo '</html>'
} > "$here/dist/index.html"

echo "built $here/dist/index.html ($(wc -c < "$here/dist/index.html") bytes)"
