#!/bin/bash
# macdeployqt skips libraries that Homebrew's libraries name by @rpath: copy them too.
# Usage: bundle-rpath.sh App.app [library directory]
set -euo pipefail
FW="$1/Contents/Frameworks"
LIB="${2:-$(brew --prefix)/lib}"
while :; do
	missing=$(otool -L "$FW"/*.dylib | sed -nE 's|^[[:space:]]+@rpath/([^/ ]+\.dylib) .*|\1|p' | sort -u |
		while read -r name; do [ -e "$FW/$name" ] || echo "$name"; done)
	[ -n "$missing" ] || break
	for name in $missing; do
		echo "$name"
		cp -L "$LIB/$name" "$FW/$name"
		chmod u+w "$FW/$name"
		install_name_tool -id "@executable_path/../Frameworks/$name" "$FW/$name"
		otool -L "$FW/$name" | sed -nE "s#^[[:space:]]+(/(opt/homebrew|usr/local)/[^ ]+) .*#\1#p" | while read -r dep; do
			install_name_tool -change "$dep" "@rpath/$(basename "$dep")" "$FW/$name"
		done
		otool -l "$FW/$name" | grep -q "path @loader_path " || install_name_tool -add_rpath @loader_path "$FW/$name"
	done
done
# A search path into Homebrew would win over the copies on a Mac that has Homebrew
for lib in "$FW"/*.dylib; do
	otool -l "$lib" | sed -nE 's#^ +path (/(opt/homebrew|usr/local)[^ ]*) .*#\1#p' | sort -u | while read -r path; do
		install_name_tool -delete_rpath "$path" "$lib"
	done
done
