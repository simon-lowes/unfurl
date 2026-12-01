#!/bin/bash
# Builds the macOS installer for the friends beta: one .pkg that puts the VST3, Audio Unit
# and CLAP plug-ins in /Library/Audio/Plug-Ins and the standalone app in /Applications,
# each a component the installer's "Customise" button can leave out, plus the user guide.
#
#   packaging/macos/build-pkg.sh <folder with Unfurl.vst3, .component, .clap, .app> <version> <output.pkg>
#
# The package is not signed or notarised yet (that needs an Apple Developer ID), so the
# first open needs right-click > Open, or System Settings > Privacy & Security > Open Anyway.
set -euo pipefail

SRC=$1
VERSION=$2
OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# One component package per format: id, the bundle, where it installs.
component()
{
    local id=$1 bundle=$2 dest=$3
    [ -e "$SRC/$bundle" ] || { echo "missing $SRC/$bundle" >&2; exit 1; }
    mkdir -p "$WORK/root-$id"
    cp -R "$SRC/$bundle" "$WORK/root-$id/"
    # Bundles must not be relocated to wherever an older copy happens to be, and an older
    # build must install over a newer one (a tester going back to compare), so no version
    # check. The docs component holds no bundle, so has nothing to set.
    pkgbuild --analyze --root "$WORK/root-$id" "$WORK/$id.plist"
    if [ "$id" != docs ]; then
        plutil -replace 0.BundleIsRelocatable -bool NO "$WORK/$id.plist"
        plutil -replace 0.BundleIsVersionChecked -bool NO "$WORK/$id.plist"
        [ "$(plutil -extract 0.BundleIsRelocatable raw "$WORK/$id.plist")" = false ] || { echo "$id: still relocatable" >&2; exit 1; }
    fi
    # The installer merges a payload into what is already there, so a file an older build
    # had but this one doesn't would stay inside the bundle and break its signature. The
    # old copy goes first ($3 is the volume being installed to).
    mkdir -p "$WORK/scripts-$id"
    printf '#!/bin/sh\nrm -rf "${3%%/}%s/%s"\nexit 0\n' "$dest" "$bundle" > "$WORK/scripts-$id/preinstall"
    chmod +x "$WORK/scripts-$id/preinstall"
    pkgbuild --root "$WORK/root-$id" --component-plist "$WORK/$id.plist" \
             --scripts "$WORK/scripts-$id" \
             --identifier "com.unfurl.unfurl.$id" --version "$VERSION" \
             --install-location "$dest" "$WORK/$id.pkg"
}

component vst3 Unfurl.vst3 /Library/Audio/Plug-Ins/VST3
component au Unfurl.component /Library/Audio/Plug-Ins/Components
component clap Unfurl.clap /Library/Audio/Plug-Ins/CLAP
component app Unfurl.app /Applications

# The user guide and the licences, where the conclusion page says they are.
mkdir -p "$WORK/guide/Unfurl"
cp "$HERE/../user-guide.html" "$WORK/guide/Unfurl/User guide.html"
cp "$HERE/../third-party-licences.txt" "$WORK/guide/Unfurl/Third-party licences.txt"
SRC="$WORK/guide"
component docs Unfurl "/Library/Application Support"

sed "s/@VERSION@/$VERSION/g" "$HERE/distribution.xml" > "$WORK/distribution.xml"
mkdir -p "$WORK/resources"
cp "$HERE/welcome.txt" "$HERE/conclusion.txt" "$HERE/../third-party-licences.txt" "$WORK/resources/"

productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" \
             --resources "$WORK/resources" "$OUT"

# A quick look that every component made it in.
pkgutil --expand "$OUT" "$WORK/check"
for id in vst3 au clap app docs; do
    [ -d "$WORK/check/$id.pkg" ] || { echo "the installer is missing $id" >&2; exit 1; }
done
echo "Built $OUT"
