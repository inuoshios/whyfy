#!/bin/sh
# Create the local self-signed code-signing identity Ouroboros uses.
# A stable signature lets macOS keep the Location permission across rebuilds.
set -eu

NAME="${1:-Ouroboros Local Dev}"
KEYCHAIN="${HOME}/Library/Keychains/login.keychain-db"

if security find-identity -p codesigning "$KEYCHAIN" 2>/dev/null | grep -qF "\"$NAME\""; then
    echo "Signing identity '$NAME' already exists."
    exit 0
fi

TMP=$(mktemp -d "${TMPDIR:-/tmp}/ouroboros-cert.XXXXXX")
cleanup() { rm -rf "$TMP"; }
trap cleanup EXIT INT TERM

openssl req -x509 -newkey rsa:2048 -nodes \
    -keyout "$TMP/key.pem" -out "$TMP/cert.pem" -days 3650 \
    -subj "/CN=$NAME" \
    -addext "basicConstraints=critical,CA:false" \
    -addext "keyUsage=critical,digitalSignature" \
    -addext "extendedKeyUsage=critical,codeSigning" 2>/dev/null

PASS="ouroboros-$$-$(date +%s)"
openssl pkcs12 -export -legacy -macalg sha1 \
    -keypbe PBE-SHA1-3DES -certpbe PBE-SHA1-3DES \
    -out "$TMP/cert.p12" -inkey "$TMP/key.pem" -in "$TMP/cert.pem" \
    -passout "pass:$PASS" -name "$NAME" >/dev/null 2>&1

security import "$TMP/cert.p12" -k "$KEYCHAIN" -P "$PASS" \
    -T /usr/bin/codesign -T /usr/bin/security >/dev/null

echo "Created signing identity '$NAME' in the login keychain."
echo "If codesign asks for keychain access the first time, choose Always Allow."
