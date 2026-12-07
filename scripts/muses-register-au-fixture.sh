#!/bin/bash
# CI-only fixture registration; never modifies the user's production machine.
set -euo pipefail
source_bundle="$1"
test -d "$source_bundle"
destination="$HOME/Library/Audio/Plug-Ins/Components/Liberty Muses QA.component"
mkdir -p "$(dirname "$destination")"
ditto "$source_bundle" "$destination"
plist="$destination/Contents/Info.plist"
type=$(/usr/libexec/PlistBuddy -c 'Print :AudioComponents:0:type' "$plist")
subtype=$(/usr/libexec/PlistBuddy -c 'Print :AudioComponents:0:subtype' "$plist")
manufacturer=$(/usr/libexec/PlistBuddy -c 'Print :AudioComponents:0:manufacturer' "$plist")
executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist")
printf 'MUSES AU metadata: type=%s subtype=%s manufacturer=%s executable=%s\n' "$type" "$subtype" "$manufacturer" "$executable"
test "$type" = aufx
test "$subtype" = Lmqa
test "$manufacturer" = Lbsm
file "$destination/Contents/MacOS/$executable"
# Local test component only, signed without a distribution identity.
codesign --force --sign - --timestamp=none "$destination"
codesign --verify --strict --verbose=2 "$destination"
touch "$destination"
# Refresh this runner's per-user AudioComponentRegistrar after copying.
# No global cache deletion, SIP changes, or bypass of AU validation.
killall AudioComponentRegistrar 2>/dev/null || true
log=$(mktemp)
trap 'rm -f "$log"' EXIT
for attempt in $(seq 1 12); do
  printf 'MUSES AU registration attempt %s/12\n' "$attempt"
  /usr/bin/auval -a >"$log" 2>&1 || true
  if grep -Eq '^[[:space:]]*aufx[[:space:]]+Lmqa[[:space:]]+Lbsm([[:space:]]|$)' "$log"; then
    cat "$log"
    /usr/bin/auval -v "$type" "$subtype" "$manufacturer"
    exit 0
  fi
  if [ "$attempt" -eq 6 ]; then
    # Second refresh if the daemon retained an older registry.
    killall AudioComponentRegistrar 2>/dev/null || true
  fi
  sleep 5
done
cat "$log"
echo 'MUSES AU registration failed: fixture not listed after bounded retry' >&2
exit 2
