#!/bin/sh
set -u

APP=./legacy-printer-app
if [ ! -x "$APP" ]; then
  echo "FAIL legacy-printer-app is not built" >&2
  exit 1
fi
if ! command -v curl >/dev/null 2>&1; then
  echo "FAIL curl is required" >&2
  exit 1
fi

BASE=$(mktemp -d)
SRV=
cleanup() {
  if [ -n "$SRV" ]; then
    kill "$SRV" 2>/dev/null || true
    wait "$SRV" 2>/dev/null || true
  fi
  rm -rf "$BASE"
}
trap cleanup EXIT

mkdir -p "$BASE/state" "$BASE/spool" "$BASE/ppd" "$BASE/filter" "$BASE/backend"
PORT=$((20000 + ($$ % 20000)))
URL="http://127.0.0.1:$PORT/addppd"
BOUND="ppdcsrfbound"

# Minimal valid PPD so accepted uploads pass ppdOpenFile() and PageSize checks
cat > "$BASE/valid.ppd" << 'EOF'
*PPD-Adobe: "4.3"
*FormatVersion: "4.3"
*FileVersion: "1.0"
*LanguageVersion: English
*LanguageEncoding: ISOLatin1
*PCFileName: "TEST.PPD"
*Manufacturer: "Test"
*Product: "(Test Printer)"
*ModelName: "Test Printer"
*ShortNickName: "Test Printer"
*NickName: "Test Printer"
*PSVersion: "(3010.000) 0"
*LanguageLevel: "3"
*ColorDevice: False
*DefaultColorSpace: Gray
*OpenUI *PageSize/Media Size: PickOne
*OrderDependency: 10 AnySetup *PageSize
*DefaultPageSize: Letter
*PageSize Letter/US Letter: "<</PageSize[612 792]>>setpagedevice"
*PageSize A4/A4: "<</PageSize[595 842]>>setpagedevice"
*CloseUI: *PageSize
*OpenUI *PageRegion/Media Size: PickOne
*OrderDependency: 10 AnySetup *PageRegion
*DefaultPageRegion: Letter
*PageRegion Letter/US Letter: "<</PageSize[612 792]>>setpagedevice"
*PageRegion A4/A4: "<</PageSize[595 842]>>setpagedevice"
*CloseUI: *PageRegion
*DefaultImageableArea: Letter
*ImageableArea Letter/US Letter: "0 0 612 792"
*ImageableArea A4/A4: "0 0 595 842"
*DefaultPaperDimension: Letter
*PaperDimension Letter/US Letter: "612 792"
*PaperDimension A4/A4: "595 842"
EOF

# Existing PPD used to verify failed uploads do not overwrite or delete it
cp "$BASE/valid.ppd" "$BASE/keep.orig.ppd"
printf 'KEEP_SENTINEL\n' >> "$BASE/keep.orig.ppd"
cp "$BASE/keep.orig.ppd" "$BASE/ppd/keep.ppd"

# Run with a permissive umask to confirm uploaded files still get mode 0600
umask 0000
"$APP" server \
  -o server-port="$PORT" \
  -o server-options=no-tls \
  -o listen-hostname=127.0.0.1 \
  -o user-ppd-directory="$BASE/ppd" \
  -o state-directory="$BASE/state" \
  -o spool-directory="$BASE/spool" \
  -o filter-directory="$BASE/filter" \
  -o backend-directory="$BASE/backend" \
  -o log-level=debug \
  -o log-file="$BASE/server.log" \
  >"$BASE/stdout.log" 2>&1 &
SRV=$!

i=0
while [ "$i" -lt 50 ]; do
  if curl -sS -o "$BASE/page.html" "$URL" 2>/dev/null; then
    break
  fi
  i=$((i + 1))
  sleep 0.2
done
if [ ! -s "$BASE/page.html" ]; then
  echo "FAIL server did not serve /addppd" >&2
  cat "$BASE/stdout.log" >&2 || true
  exit 1
fi

fail=0

pass() {
  echo "PASS $1"
}

fail_test() {
  echo "FAIL $1"
  fail=1
}

get_session() {
  curl -sS "$URL" | sed -n 's/.*name="session" value="\([^"]*\)".*/\1/p' | head -1
}

field_part() {
  printf -- '--%s\r\n' "$BOUND"
  printf 'Content-Disposition: form-data; name="%s"\r\n\r\n' "$1"
  printf '%s\r\n' "$2"
}

file_part() {
  printf -- '--%s\r\n' "$BOUND"
  printf 'Content-Disposition: form-data; name="ppdfiles"; filename="%s"\r\n' "$1"
  printf 'Content-Type: application/octet-stream\r\n\r\n'
  cat "$2"
  printf '\r\n'
}

end_part() {
  printf -- '--%s--\r\n' "$BOUND"
}

post_multipart() {
  curl -sS -o "$2" \
    -H "Content-Type: multipart/form-data; boundary=$BOUND" \
    --data-binary @"$1" \
    "$URL"
}

check_no_staging_dirs() {
  leftover=$(find "$BASE/ppd" -mindepth 1 -maxdepth 1 -name '.ppd-upload-*')
  if [ -n "$leftover" ]; then
    fail_test "$1 left staging dir: $leftover"
  fi
}

check_keep_intact() {
  if [ ! -f "$BASE/ppd/keep.ppd" ]; then
    fail_test "$1 deleted keep.ppd"
    return 1
  fi
  if ! cmp -s "$BASE/keep.orig.ppd" "$BASE/ppd/keep.ppd"; then
    fail_test "$1 modified keep.ppd"
    return 1
  fi
  return 0
}

# 1. Multipart add-ppdfiles with no session field
{
  field_part "action" "add-ppdfiles"
  file_part "evil.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t1.body"
post_multipart "$BASE/t1.body" "$BASE/t1.html"
if grep -q "Invalid form submission." "$BASE/t1.html" && \
   [ ! -f "$BASE/ppd/evil.ppd" ] && \
   ! grep -F "Creating file: $BASE/ppd/evil.ppd" "$BASE/server.log" >/dev/null; then
  pass "no-session add-ppdfiles was rejected without touching user_ppd_dir"
else
  fail_test "no-session add-ppdfiles"
fi
check_no_staging_dirs "t1"

# 2. Multipart add-ppdfiles with empty session field
{
  field_part "session" ""
  field_part "action" "add-ppdfiles"
  file_part "empty.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t2.body"
post_multipart "$BASE/t2.body" "$BASE/t2.html"
if grep -q "Invalid form submission." "$BASE/t2.html" && [ ! -f "$BASE/ppd/empty.ppd" ]; then
  pass "empty-session add-ppdfiles was rejected"
else
  fail_test "empty-session add-ppdfiles"
fi
check_no_staging_dirs "t2"

# 3. Multipart add-ppdfiles with invalid session before file
{
  field_part "session" "bad-session-token"
  field_part "action" "add-ppdfiles"
  file_part "bad.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t3.body"
post_multipart "$BASE/t3.body" "$BASE/t3.html"
if grep -q "Invalid form submission." "$BASE/t3.html" && [ ! -f "$BASE/ppd/bad.ppd" ]; then
  pass "invalid-session add-ppdfiles was rejected"
else
  fail_test "invalid-session add-ppdfiles"
fi
check_no_staging_dirs "t3"

# 4. File overwriting existing keep.ppd sent before missing session
{
  file_part "keep.ppd" "$BASE/valid.ppd"
  field_part "action" "add-ppdfiles"
  end_part
} > "$BASE/t4.body"
post_multipart "$BASE/t4.body" "$BASE/t4.html"
if grep -q "Invalid form submission." "$BASE/t4.html" && check_keep_intact "t4"; then
  pass "overwrite before missing session left keep.ppd intact"
else
  fail_test "overwrite before missing session"
fi
check_no_staging_dirs "t4"

# 5. File overwriting existing keep.ppd sent before invalid session
{
  file_part "keep.ppd" "$BASE/valid.ppd"
  field_part "action" "add-ppdfiles"
  field_part "session" "wrong-token"
  end_part
} > "$BASE/t5.body"
post_multipart "$BASE/t5.body" "$BASE/t5.html"
if grep -q "Invalid form submission." "$BASE/t5.html" && check_keep_intact "t5"; then
  pass "overwrite before invalid session left keep.ppd intact"
else
  fail_test "overwrite before invalid session"
fi
check_no_staging_dirs "t5"

# 6. Valid session, overwrite keep.ppd, then trailing invalid session
SESSION=$(get_session)
{
  field_part "session" "$SESSION"
  field_part "action" "add-ppdfiles"
  file_part "keep.ppd" "$BASE/valid.ppd"
  field_part "session" "wrong-second-token"
  end_part
} > "$BASE/t6.body"
post_multipart "$BASE/t6.body" "$BASE/t6.html"
if grep -q "Invalid form submission." "$BASE/t6.html" && check_keep_intact "t6"; then
  pass "valid session followed by invalid session left keep.ppd intact"
else
  fail_test "valid session followed by invalid session"
fi
check_no_staging_dirs "t6"

# 7. Multipart delete-ppdfiles with no session
{
  field_part "action" "delete-ppdfiles"
  printf -- '--%s\r\n' "$BOUND"
  printf 'Content-Disposition: form-data; name="\tkeep.ppd"\r\n\r\non\r\n'
  end_part
} > "$BASE/t7.body"
post_multipart "$BASE/t7.body" "$BASE/t7.html"
if grep -q "Invalid form submission." "$BASE/t7.html" && check_keep_intact "t7"; then
  pass "no-session multipart delete-ppdfiles left keep.ppd intact"
else
  fail_test "no-session multipart delete-ppdfiles"
fi
check_no_staging_dirs "t7"

# 8. Multipart refresh-ppdfiles with no session
{
  field_part "action" "refresh-ppdfiles"
  end_part
} > "$BASE/t8.body"
post_multipart "$BASE/t8.body" "$BASE/t8.html"
if grep -q "Invalid form submission." "$BASE/t8.html" && \
   ! grep -q "Driver list refreshed." "$BASE/t8.html"; then
  pass "no-session multipart refresh-ppdfiles was rejected"
else
  fail_test "no-session multipart refresh-ppdfiles"
fi
check_no_staging_dirs "t8"

# 9. Valid upload with session before file (also verify mode 0600 under umask 0000)
SESSION=$(get_session)
{
  field_part "session" "$SESSION"
  field_part "action" "add-ppdfiles"
  file_part "good.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t9.body"
post_multipart "$BASE/t9.body" "$BASE/t9.html"
if grep -q "PPD file(s) uploaded." "$BASE/t9.html" && [ -f "$BASE/ppd/good.ppd" ]; then
  mode=$(stat -c '%a' "$BASE/ppd/good.ppd")
  if [ "$mode" = "600" ]; then
    pass "valid upload (session first) succeeded with mode 0600"
  else
    fail_test "good.ppd had mode $mode instead of 600"
  fi
else
  fail_test "valid upload (session first)"
fi
check_no_staging_dirs "t9"

# 10. Valid upload with file before valid session
SESSION=$(get_session)
{
  file_part "reordered.ppd" "$BASE/valid.ppd"
  field_part "action" "add-ppdfiles"
  field_part "session" "$SESSION"
  end_part
} > "$BASE/t10.body"
post_multipart "$BASE/t10.body" "$BASE/t10.html"
if grep -q "PPD file(s) uploaded." "$BASE/t10.html" && [ -f "$BASE/ppd/reordered.ppd" ]; then
  mode=$(stat -c '%a' "$BASE/ppd/reordered.ppd")
  if [ "$mode" = "600" ]; then
    pass "valid upload (file before session) succeeded with mode 0600"
  else
    fail_test "reordered.ppd had mode $mode instead of 600"
  fi
else
  fail_test "valid upload (file before session)"
fi
check_no_staging_dirs "t10"

# 11. Valid session + uploaded file with non-add action must not commit file
SESSION=$(get_session)
{
  field_part "session" "$SESSION"
  field_part "action" "refresh-ppdfiles"
  file_part "not_added.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t11.body"
post_multipart "$BASE/t11.body" "$BASE/t11.html"
if grep -q "Driver list refreshed." "$BASE/t11.html" && [ ! -f "$BASE/ppd/not_added.ppd" ]; then
  pass "refresh-ppdfiles did not commit uploaded file"
else
  fail_test "refresh-ppdfiles committed uploaded file"
fi
check_no_staging_dirs "t11"

# 12. Urlencoded delete-ppdfiles with no session
curl -sS -o "$BASE/t12.html" \
  -H 'Content-Type: application/x-www-form-urlencoded' \
  --data-binary 'action=delete-ppdfiles&%09keep.ppd=on' \
  "$URL"
if grep -q "Invalid form submission." "$BASE/t12.html" && check_keep_intact "t12"; then
  pass "no-session urlencoded delete-ppdfiles was rejected"
else
  fail_test "no-session urlencoded delete-ppdfiles"
fi

# 13. rename() failure for a later file must not roll back earlier PPDs or clear reports
cp "$BASE/valid.ppd" "$BASE/ppd/k.ppd"
mkdir -p "$BASE/ppd/z.ppd"
SESSION=$(get_session)
{
  field_part "session" "$SESSION"
  field_part "action" "add-ppdfiles"
  file_part "k.ppd" "$BASE/valid.ppd"
  file_part "z.ppd" "$BASE/valid.ppd"
  file_part "zz.ppd" "$BASE/valid.ppd"
  end_part
} > "$BASE/t13.body"
post_multipart "$BASE/t13.body" "$BASE/t13.html"
if [ -f "$BASE/ppd/k.ppd" ] && \
   [ -d "$BASE/ppd/z.ppd" ] && \
   [ -f "$BASE/ppd/zz.ppd" ] && \
   grep -q "z.ppd: Cannot create file - Is a directory" "$BASE/t13.html" && \
   grep -q "k.ppd: OK" "$BASE/t13.html" && \
   grep -q "zz.ppd: OK" "$BASE/t13.html"; then
  pass "rename failure skipped only failed file and preserved reports"
else
  fail_test "rename failure regression"
fi
check_no_staging_dirs "t13"

exit "$fail"
