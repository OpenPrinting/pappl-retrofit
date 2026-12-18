#!/bin/sh
# Scan with the SANE "test" backend through the pappl-retrofit SANE helpers
# and check the PNM files.  Skips when the "test" backend is not installed.
set -u

SCAN=./test_sane_scan
if [ ! -x "$SCAN" ]; then
  echo "FAIL test_sane_scan is not built" >&2
  exit 1
fi

BASE=$(mktemp -d)
trap 'rm -rf "$BASE"' EXIT
echo test > "$BASE/dll.conf"
SANE_CONFIG_DIR=$BASE
export SANE_CONFIG_DIR

fail=0

# check FILE MAGIC BITS_PER_PIXEL
check() {
  file=$1 magic=$2 bits=$3
  if [ ! -f "$file" ]; then
    echo "FAIL $file missing"; fail=1; return
  fi
  if [ -e "$file.part" ]; then
    echo "FAIL $file.part left behind"; fail=1
  fi
  if [ "$(sed -n 1p "$file")" != "$magic" ]; then
    echo "FAIL $file: magic is not $magic"; fail=1; return
  fi
  set -- $(sed -n 3p "$file")
  w=$1 h=$2
  if [ "$magic" = P4 ]; then lines=3; else lines=4; fi
  hdr=$(head -n $lines "$file" | wc -c)
  data=$(( (w * bits + 7) / 8 * h ))
  size=$(wc -c < "$file")
  if [ "$w" -le 0 ] || [ "$h" -le 0 ] || [ "$size" -ne $((hdr + data)) ]; then
    echo "FAIL $file: ${w}x${h}, $size bytes, expected $((hdr + data))"; fail=1
  else
    echo "PASS $file: $magic ${w}x${h}"
  fi
}

# scan NAME [OPTION=VALUE ...]
scan() {
  name=$1; shift
  $SCAN test:0 "$BASE/$name.pnm" resolution=50 "$@"
  rc=$?
  if [ $rc -eq 77 ]; then
    echo "SKIP SANE test backend not available"
    exit 77
  fi
  [ $rc -eq 0 ] || fail=1
}

scan gray8
check "$BASE/gray8.pnm" P5 8

scan gray1 depth=1
check "$BASE/gray1.pnm" P4 1

scan gray16 depth=16
check "$BASE/gray16.pnm" P5 16

scan color8 mode=Color
check "$BASE/color8.pnm" P6 24

scan color16 mode=Color depth=16
check "$BASE/color16.pnm" P6 48

scan threepass mode=Color three-pass=yes
check "$BASE/threepass.pnm" P6 24

scan hand hand-scanner=yes
check "$BASE/hand.pnm" P5 8

# An unwritable output must fail and leave nothing behind
if $SCAN test:0 "$BASE/missing-dir/out.pnm" >/dev/null; then
  echo "FAIL scan into a missing directory succeeded"; fail=1
else
  echo "PASS scan into a missing directory fails"
fi

exit $fail
