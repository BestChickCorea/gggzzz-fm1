#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Put the web site on the gh-pages branch, which GitHub Pages serves (Settings > Pages > Deploy from a branch:
# gh-pages, / (root)). Run ./build.sh and copy build/site to site first.
set -e
cd "$(dirname "$0")/.."
python3 tools/make_pages.py build/pages
T=$(mktemp -d)/index
export GIT_INDEX_FILE="$T"
git --work-tree=build/pages add -A -f .
TREE=$(git write-tree)
unset GIT_INDEX_FILE
git fetch -q origin gh-pages 2>/dev/null && PARENT="-p FETCH_HEAD" || PARENT=
COMMIT=$(git commit-tree "$TREE" $PARENT -m "The site, from $(git rev-parse --short HEAD)")
git push origin "$COMMIT:refs/heads/gh-pages"
