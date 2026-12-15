#/bin/bash
set -e
mkdir -p Play/Applications/Play.app
rsync -a ../build/Source/ui_ios/Release-iphoneos/Play.app/* Play/Applications/Play.app
chmod -R 775 Play
# Debian versions must start with a digit, so clones without tags (such as forks) get 0.0-g<hash>
VERSION=$(git describe 2>/dev/null || echo "0.0-g$(git rev-parse --short HEAD)")
sed "s/Version: .*/Version: ${VERSION}/" Play/DEBIAN/control_template > Play/DEBIAN/control
dpkg-deb -Zgzip -b Play
dpkg-scanpackages -m . /dev/null > Packages
bzip2 Packages
