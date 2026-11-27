#!/bin/bash
# scripts/public-export.sh — materialize the PUBLIC GitHub repo as a filtered
# export of this private source tree.
#
# THE PUBLIC REPO IS DERIVED. Never edit it by hand after materialization:
# every change flows from this source tree through this script. Re-run to
# converge; DEST/.git is never touched.
#
# The exported subset is exactly:
#   src/ test/ web/ scripts/ docs/ public/ build.zig STYLE.md .clang-format
# with public/* overlaid onto the DEST root (public/README.md -> README.md,
# public/.gitignore -> .gitignore, public/.github/ -> .github/, ...).
# CONTINUE.md, cache/, zig-out/, and .zig-cache/ never leave this repository.
#
# Usage: scripts/public-export.sh [DEST]
#   DEST defaults to ../usfx-public relative to this repo's root. A relative
#   DEST argument is also resolved against that root, so the script works from
#   any cwd.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
DEST_INPUT="${1:-../usfx-public}"
case "$DEST_INPUT" in
  /*) DEST="$DEST_INPUT" ;;
  *)  DEST="$ROOT/$DEST_INPUT" ;;
esac

die() { echo "public-export: ERROR: $*" >&2; exit 1; }

# --- preflight: fail before touching DEST ----------------------------------
[[ "$DEST" != "$ROOT" ]] || die "DEST must not be the source repository root"
command -v rsync >/dev/null 2>&1 || die "rsync is required"

for file in build.zig STYLE.md .clang-format; do
  [[ -f "$ROOT/$file" ]] || die "$file is missing from the source tree"
done
[[ -d "$ROOT/public" ]] || die "public/ overlay directory is missing"

for file in LICENSE NOTICES.md PROVENANCE.md README.md .gitignore .github/workflows/ci.yml; do
  [[ -f "$ROOT/public/$file" ]] || die "public/$file is missing from the overlay"
done

for dir in src test web scripts docs; do
  [[ -d "$ROOT/$dir" ]] || die "source directory $dir/ is missing"
done

mkdir -p "$DEST"
DEST="$(cd "$DEST" && pwd -P)"

# --- sync: per-directory --delete makes re-runs converge --------------------
for dir in src test web scripts docs public; do
  mkdir -p "$DEST/$dir"
  rsync -a --delete "$ROOT/$dir/" "$DEST/$dir/" || die "rsync failed for $dir/"
done
for file in build.zig STYLE.md .clang-format; do
  cp -p "$ROOT/$file" "$DEST/$file" || die "failed to copy $file"
done

# overlay public/* onto the DEST root (dotfiles and dot-directories too:
# .gitignore, .github/ - the latter is a tree, so sync it instead of cp)
for src in "$ROOT"/public/.[!.]* "$ROOT"/public/*; do
  [[ -e "$src" ]] || continue
  base="$(basename "$src")"
  [[ "$base" == "." || "$base" == ".." ]] && continue
  if [[ -d "$src" ]]; then
    mkdir -p "$DEST/$base"
    rsync -a --delete "$src/" "$DEST/$base/" || die "overlay failed for $base"
  else
    cp -p "$src" "$DEST/$base" || die "overlay failed for $base"
  fi
done

# --- explicit cleanup of hard exclusions (stale DEST junk removed) ----------
# DEST/.git is never matched or touched.
EXCLUDED=(CONTINUE.md cache zig-out .zig-cache .DS_Store)
for pat in "${EXCLUDED[@]}"; do
  find "$DEST" -name .git -prune -o -name "$pat" -prune -exec rm -rf {} + 2>/dev/null || true
done

# --- verification -----------------------------------------------------------
echo "public-export: verifying $DEST"

for pat in "${EXCLUDED[@]}"; do
  hit="$(find "$DEST" -name .git -prune -o -name "$pat" -print -quit 2>/dev/null)"
  [[ -z "$hit" ]] || die "hard exclusion violated: '$pat' found at $hit"
done
echo "  exclusions: OK (CONTINUE.md, cache/, zig-out/, .zig-cache/, .DS_Store)"

for dir in src test web scripts docs; do
  [[ -d "$DEST/$dir" ]] || die "$dir/ did not copy"
  n="$(find "$DEST/$dir" -type f | wc -l | tr -d ' ')"
  [[ "$n" -gt 0 ]] || die "$dir/ copied empty"
done
echo "  sources: OK (src/, test/, web/, scripts/, docs/)"

for file in README.md NOTICES.md PROVENANCE.md .gitignore LICENSE \
            .github/workflows/ci.yml public/README.md build.zig STYLE.md .clang-format; do
  [[ -f "$DEST/$file" ]] || die "expected file $file is missing from the export"
done
echo "  overlay: OK (README.md, NOTICES.md, PROVENANCE.md, .gitignore, LICENSE, .github/workflows/ci.yml)"

# --- summary ----------------------------------------------------------------
n_files="$(find "$DEST" -name .git -prune -o -type f -print | wc -l | tr -d ' ')"
n_bytes="$(find "$DEST" -name .git -prune -o -type f -exec stat -f%z {} + | awk '{s += $1} END {printf "%.0f", s + 0}')"
echo "public-export: OK"
echo "  destination: $DEST"
echo "  files: $n_files"
echo "  bytes: $n_bytes"
echo "  top-level layout:"
for entry in "$DEST"/* "$DEST"/.[!.]*; do
  [[ -e "$entry" ]] || continue
  printf '    %s\n' "$(basename "$entry")"
done | sort -u
