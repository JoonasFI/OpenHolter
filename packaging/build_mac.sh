#!/bin/sh
# Builds OpenHolter.app and, with a Developer ID, a signed and notarized OpenHolter-<version>.dmg.
#
#   ./packaging/build_mac.sh            # ad hoc signature, for this Mac only
#   ./packaging/build_mac.sh --release  # Developer ID signature, notarization, dmg
#
# --release needs a "Developer ID Application" certificate in the keychain and notarization
# credentials saved with: xcrun notarytool store-credentials openholter
# Output goes outside the repo on purpose: a folder synced by iCloud adds extended attributes that
# codesign refuses. Needs a virtual environment with: pip install -e '.[desktop]' pyinstaller
set -eu
cd "$(dirname "$0")/.."
PY="${PYTHON:-.venv-build/bin/python}"
OUT="${OPENHOLTER_BUILD:-$HOME/Library/Caches/openholter-build}"
PROFILE="${OPENHOLTER_NOTARY_PROFILE:-openholter}"
VERSION=$("$PY" -c "import openholter; print(openholter.__version__)")
APP="$OUT/dist/OpenHolter.app"

RELEASE=0
[ "${1:-}" = "--release" ] && RELEASE=1
if [ $RELEASE = 1 ]; then
  IDENTITY=$(security find-identity -v -p codesigning | sed -n 's/.*"\(Developer ID Application: [^"]*\)".*/\1/p' | head -1)
  [ -n "$IDENTITY" ] || { echo "No 'Developer ID Application' certificate in the keychain." >&2; exit 1; }
  export OPENHOLTER_SIGN_IDENTITY="$IDENTITY"
  echo "Signing as: $IDENTITY"
  # The notarization credentials live in the login keychain, which is locked while the Mac sleeps
  # or sits at the lock screen: check now, not after the build.
  xcrun notarytool history --keychain-profile "$PROFILE" >/dev/null 2>&1 || {
    echo "Notarization credentials '$PROFILE' are not available (keychain locked or not saved)." >&2
    echo "Unlock the Mac, or save them with: xcrun notarytool store-credentials $PROFILE" >&2
    exit 1; }
fi

"$PY" packaging/make_icon.py "$OUT/icons"
"$PY" -m PyInstaller --noconfirm --log-level WARN --distpath "$OUT/dist" --workpath "$OUT/work" packaging/openholter.spec

if [ $RELEASE = 0 ]; then
  codesign --verify --deep --strict "$APP"
  echo "$APP"
  exit 0
fi

# Sign once more from the outside in, with the hardened runtime and a secure timestamp, as
# notarization requires.
codesign --force --deep --options runtime --timestamp \
  --entitlements packaging/entitlements.plist --sign "$IDENTITY" "$APP"
codesign --verify --deep --strict "$APP"

# Notarize the app itself, so the ticket can be stapled to it (works offline after copying).
ZIP="$OUT/OpenHolter-$VERSION.zip"
rm -f "$ZIP"
ditto -c -k --keepParent "$APP" "$ZIP"
xcrun notarytool submit "$ZIP" --keychain-profile "$PROFILE" --wait
xcrun stapler staple "$APP"
rm -f "$ZIP"

# The dmg: the app and a link to Applications for dragging.
DMG="$OUT/OpenHolter-$VERSION.dmg"
STAGE="$OUT/dmg"
rm -rf "$STAGE" "$DMG"
mkdir -p "$STAGE"
ditto "$APP" "$STAGE/OpenHolter.app"
ln -s /Applications "$STAGE/Applications"
hdiutil create -volname "OpenHolter $VERSION" -srcfolder "$STAGE" -format UDZO -ov "$DMG" >/dev/null
rm -rf "$STAGE"
codesign --sign "$IDENTITY" --timestamp "$DMG"
until xcrun notarytool history --keychain-profile "$PROFILE" >/dev/null 2>&1; do
  echo "Waiting for the keychain to be unlocked…"; sleep 60
done
xcrun notarytool submit "$DMG" --keychain-profile "$PROFILE" --wait
xcrun stapler staple "$DMG"
spctl --assess --type open --context context:primary-signature -v "$DMG"
spctl --assess --type execute -v "$APP"
echo "$DMG"
